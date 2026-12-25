#include "Engine/Systems/Scene/SceneSystem.h"

#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Runtime/FrameProfiler.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/RenderExtraction/Runtime/SceneRenderBridge.h"
#include "Engine/Systems/Scene/SceneCommandBuffer.h"

#include <iostream>

namespace Engine
{

	namespace
	{

		void ServeContent(const SceneServices& services)
		{
			if (services.Content)
			{
				services.Content->SetServices(services.Render, services.Assets, services.Jobs);
			}
		}

	} // namespace

	void SceneSystem::SetProject(std::shared_ptr<const ProjectFiles> files, const TypeRegistry* types, SceneContent* content)
	{
		services.Project = std::move(files);
		services.Types = types;
		services.Content = content;
		ServeContent(services);

		for (auto& [name, loaded] : scenes)
		{
			(void)name;
			InjectServices(*loaded.Instance);
		}
	}

	void SceneSystem::SetServices(SceneServices value)
	{
		// The project may have been set before the engine started.
		value.Project = value.Project ? std::move(value.Project) : std::move(services.Project);
		value.Types = value.Types ? value.Types : services.Types;
		value.Content = value.Content ? value.Content : services.Content;
		services = std::move(value);
		ServeContent(services);
		services.Behaviors = &behaviorRegistry;

		for (auto& [name, loaded] : scenes)
		{
			(void)name;
			InjectServices(*loaded.Instance);
		}
	}

	void SceneSystem::RegisterSceneType(std::string name, SceneFactory sceneFactory)
	{
		if (awake && scenes.contains(name))
		{
			throw std::runtime_error("Scene instance with name '" + name + "' is already registered.");
		}

		sceneCatalog.Register(name, sceneFactory);

		if (awake)
		{
			AddLoaded(name, sceneFactory(name));
		}
	}

	bool SceneSystem::RemoveSceneType(std::string_view name)
	{
		const auto loaded = scenes.find(std::string(name));

		if (loaded != scenes.end())
		{
			if (loaded->second.Instance == activeScene)
			{
				return false;
			}

			// The renderer lets go of a scene when it draws the next one, which may not have been yet.
			if (auto* bridge = services.Render ? services.Render->Bridge : nullptr; bridge && bridge->GetAttached() == loaded->second.Instance.get())
			{
				bridge->Attach(nullptr, 0);
			}

			scenes.erase(loaded);
		}

		if (pendingScene == name)
		{
			pendingScene.clear();
		}

		sceneCatalog.Remove(name);
		return true;
	}

	void SceneSystem::AddLoaded(const std::string& name, std::shared_ptr<Scene> scene)
	{
		if (!scene)
		{
			throw std::invalid_argument("SceneSystem: scene '" + name + "' is null.");
		}

		if (services.HasCore())
		{
			InjectServices(*scene);
		}

		SceneId id(nextSceneId++);
		scenes.emplace(name, LoadedScene{ id, std::move(scene), false });
	}

	int SceneSystem::Awake()
	{
		if (!services.HasCore())
		{
			std::cerr << "[SceneSystem] Required engine services were not injected before Awake.\n";
			return -1;
		}

		int err = 0;
		// Construct runtime instances from this system's explicit catalog (no global
		// registration or static initialisation).
		for (const SceneCatalog::Descriptor& descriptor : sceneCatalog.GetDescriptors())
		{
			if (scenes.contains(descriptor.Name))
			{
				continue;
			}

			std::shared_ptr<Scene> scene = descriptor.Create(descriptor.Name);

			if (!scene)
			{
				std::cerr << "[SceneSystem] Scene factory '" << descriptor.Name << "' returned null.\n";
				err = err ? err : -1;
				continue;
			}

			AddLoaded(descriptor.Name, std::move(scene));
		}

		for (auto& [name, loaded] : scenes)
		{
			(void)name;
			InjectServices(*loaded.Instance);
		}

		if (startupSceneName.empty() && !scenes.empty())
		{
			startupSceneName = scenes.begin()->first;
		}

		if (!startupSceneName.empty() && !scenes.contains(startupSceneName))
		{
			std::cerr << "[SceneSystem] Startup scene '" << startupSceneName << "' is not registered.\n";
			err = err ? err : -1;
		}

		awake = true;
		return err;
	}

	int SceneSystem::Init()
	{
		if (startupSceneName.empty())
		{
			return 0;
		}

		auto it = scenes.find(startupSceneName);

		if (it == scenes.end())
		{
			return -1;
		}

		return ActivateLoaded(it->second, it->first);
	}

	int SceneSystem::ActivateLoaded(LoadedScene& loaded, const std::string& name)
	{
		activeScene = loaded.Instance;
		activeSceneId = loaded.Id;
		InjectServices(*activeScene);

		int err = 0;

		if (!loaded.Awakened)
		{
			loaded.Awakened = true;
			activeScene->InternalSceneAwake();

			if (const int result = activeScene->Awake(); result != 0)
			{
				std::cerr << "[SceneSystem] Scene '" << name << "' failed to Awake.\n";
				err = result;
			}
		}

		++enterCount;
		activeScene->InternalSceneInit();

		if (const int result = activeScene->Init(); result != 0)
		{
			std::cerr << "[SceneSystem] Scene '" << name << "' failed to Init.\n";
			err = err ? err : result;
		}

		activeScene->InternalScenePostInit();
		return err;
	}

	void SceneSystem::ExitActive()
	{
		if (!activeScene)
		{
			return;
		}

		activeScene->GetLoader().Clear();

		if (activeScene->Exit() != 0)
		{
			std::cerr << "[SceneSystem] Scene '" << activeScene->GetName() << "' failed to Exit.\n";
		}

		activeScene->InternalSceneExit();
	}

	template <typename Work> void SceneSystem::Guard(const Work& work)
	{
		if (!onFailure)
		{
			work();
			return;
		}

		try
		{
			work();
		}
		catch (const std::exception& error)
		{
			if (!onFailure(error.what()))
			{
				throw;
			}
		}
	}

	void SceneSystem::BeginFrame(bool startTransformTracking)
	{
		Guard(
			[&]
			{
				if (!pendingScene.empty())
				{
					std::string name = std::move(pendingScene);
					pendingScene.clear();
					pendingReload = false;
					SetScene(name);
				}
				else if (pendingReload)
				{
					pendingReload = false;
					ReloadActiveScene();
				}

				if (activeScene && startTransformTracking)
				{
					activeScene->BeginFrameTransformTracking();
				}

				if (IsLoading())
				{
					if (loadingBudget > 0.0)
					{
						activeScene->GetLoader().Run(loadingBudget);
					}
					else
					{
						activeScene->GetLoader().Finish();
					}
				}
			});
	}

	std::size_t SceneSystem::GetPendingContentCount() const
	{
		return services.Content ? services.Content->GetPendingCount() : 0;
	}

	const std::string& SceneSystem::GetLoadingText() const
	{
		static const std::string none;
		return activeScene ? activeScene->GetLoader().GetText() : none;
	}

	void SceneSystem::Update(double dt)
	{
		Guard(
			[&]
			{
				if (activeScene && !IsLoading())
				{
					if (services.Content)
					{
						services.Content->Update(*activeScene);
					}

					activeScene->InternalSceneUpdate(dt);

					if (services.Profiler && services.Profiler->IsMeasuring())
					{
						{
							FrameProfiler::Scope scope(*services.Profiler, "Scene: scene update");
							activeScene->Update(dt);
						}

						FrameProfiler::Scope scope(*services.Profiler, "Scene: timers");
						activeScene->InternalScenePostUpdate(dt);
						return;
					}

					activeScene->Update(dt);
					activeScene->InternalScenePostUpdate(dt);
				}
			});
	}

	void SceneSystem::FixedUpdate(unsigned int tickThisSecond)
	{
		Guard(
			[&]
			{
				if (activeScene && !IsLoading())
				{
					activeScene->InternalFixedUpdate(tickThisSecond);
					activeScene->FixedUpdate(tickThisSecond);
					activeScene->InternalFixedPostUpdate(tickThisSecond);
				}
			});
	}

	int SceneSystem::Exit()
	{
		ExitActive();
		activeScene.reset();
		activeSceneId = {};
		scenes.clear();
		awake = false;
		return 0;
	}

	void SceneSystem::OnEngineStateChanged(EngineState previous, EngineState current)
	{
		if (activeScene)
		{
			activeScene->InternalStateChanged(previous, current);
		}

		if (current == EngineState::Stopped && previous != EngineState::None)
		{
			RequestReload();
		}
	}

	void SceneSystem::SetScene(const std::string& name)
	{
		auto it = scenes.find(name);

		if (it == scenes.end())
		{
			throw std::runtime_error("Scene with name '" + name + "' does not exist.");
		}

		ExitActive();
		ActivateLoaded(it->second, it->first);
	}

	void SceneSystem::ReleaseScenes()
	{
		ExitActive();
		activeScene.reset();
		activeSceneId = {};
		scenes.clear();
		pendingScene.clear();
		pendingReload = false;
		awake = false;
	}

	void SceneSystem::RebuildScenes(const std::string& activeName)
	{
		if (!scenes.empty() || activeScene)
		{
			ReleaseScenes();
		}

		if (Awake() != 0)
		{
			std::cerr << "[SceneSystem] Some scenes could not be rebuilt.\n";
		}

		const std::string& name = !activeName.empty() && scenes.contains(activeName) ? activeName : startupSceneName;

		if (!name.empty() && scenes.contains(name))
		{
			SetScene(name);
		}
	}

	void SceneSystem::ReloadActiveScene()
	{
		if (!activeScene)
		{
			return;
		}

		const std::string name = GetActiveSceneName();
		ExitActive();
		auto it = scenes.find(name);

		if (it != scenes.end())
		{
			ActivateLoaded(it->second, it->first);
		}

		++reloadCount;
	}

	std::string SceneSystem::GetActiveSceneName() const
	{
		for (const auto& [name, loaded] : scenes)
		{
			if (loaded.Instance == activeScene)
			{
				return name;
			}
		}

		return {};
	}

	SceneId SceneSystem::FindSceneId(std::string_view name) const
	{
		auto it = scenes.find(std::string(name));
		return it == scenes.end() ? SceneId{} : it->second.Id;
	}

	std::vector<std::string> SceneSystem::GetSceneNames() const
	{
		std::vector<std::string> names;
		names.reserve(scenes.size());

		for (const auto& [name, loaded] : scenes)
		{
			(void)loaded;
			names.push_back(name);
		}

		return names;
	}

	void SceneSystem::InjectServices(Scene& scene)
	{
		SceneServices injected = services;
		injected.Behaviors = &behaviorRegistry;
		scene.SetServices(std::move(injected));
	}

} // namespace Engine
