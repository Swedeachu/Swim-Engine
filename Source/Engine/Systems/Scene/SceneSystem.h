#pragma once

#include "Scene.h"
#include "SceneCatalog.h"
#include "SceneId.h"

#include "Engine/EngineState.h"
#include "Engine/Machine.h"
#include "Engine/Systems/Entity/BehaviorRegistry.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Engine
{

	// Owns the loaded scenes, the scene/behaviour type catalogs and the active scene.
	//
	// Lifecycle of a scene: Awake once (when first activated), then Init each time it
	// becomes active (or is reloaded), Update/FixedUpdate while active, and Exit when it
	// is left (Exit destroys its entities, so the next Init starts from scratch).
	//
	// What Init adds to the scene's loader (Scene::GetLoader) is done over the next frames,
	// and Update and FixedUpdate wait for it.
	//
	// Engine state transitions are forwarded to the active scene (behaviour
	// OnPlay/OnPause/OnResume/OnStop, then Scene::OnStateChanged). Entering Stopped
	// resets the active scene to its initial state at the start of the next frame, so a
	// later Play starts fresh; the reset is deferred because a transition may be
	// requested from inside a behaviour or a UI callback.
	class SceneSystem : public Machine
	{

	  public:

		using SceneFactory = SceneCatalog::Factory;

		// Services shared with every scene. The behaviour registry is always this
		// system's own.
		void SetServices(SceneServices value);

		// What scenes find in SceneServices::Project, Types and Content from now on. The content is
		// kept up to date every frame.
		void SetProject(std::shared_ptr<const ProjectFiles> files, const TypeRegistry* types, SceneContent* content = nullptr);

		const SceneServices& GetServices() const { return services; }

		template <typename T> void RegisterSceneType(const std::string& name)
		{
			RegisterSceneType(name,
				[](const std::string& instanceName)
				{
					return std::static_pointer_cast<Scene>(std::make_shared<T>(instanceName));
				});
		}

		// While the system runs (game code that was loaded late) its instance is made at once.
		void RegisterSceneType(std::string name, SceneFactory factory);

		// Takes a scene type and its instance out again. False while it is the active scene.
		bool RemoveSceneType(std::string_view name);

		template <typename T> void RegisterBehaviorType(const std::string& name) { behaviorRegistry.Register<T>(name); }

		BehaviorRegistry& GetBehaviorRegistry() { return behaviorRegistry; }

		void SetStartupScene(std::string name) { startupSceneName = std::move(name); }

		const std::string& GetStartupScene() const { return startupSceneName; }

		// Adds an already-constructed scene instance under `name`.
		template <typename T, typename... Args> T& RegisterScene(const std::string& name, Args&&... args)
		{
			if (scenes.contains(name))
			{
				throw std::runtime_error("Scene instance with name '" + name + "' is already registered.");
			}

			auto scene = std::make_shared<T>(std::forward<Args>(args)...);
			T& ref = *scene;
			AddLoaded(name, std::move(scene));
			return ref;
		}

		int Awake() override;

		int Init() override;

		// Applies deferred scene switches/resets and starts transform tracking. Pass false when an
		// extraction reads the moved transforms: the caller then restarts tracking right after it
		// (Scene::BeginFrameTransformTracking), so no move is dropped.
		void BeginFrame(bool startTransformTracking = true);

		void Update(double dt) override;

		void FixedUpdate(unsigned int tickThisSecond) override;

		int Exit() override;

		// Asked when a scene, or a behaviour in it, throws while it is entered, loaded or updated:
		// true when that was dealt with and the program goes on. None (as in a game): it ends it.
		using FailureHandler = std::function<bool(const std::string& what)>;

		void SetFailureHandler(FailureHandler handler) { onFailure = std::move(handler); }

		// Engine state transition (from the EngineStateMachine).
		void OnEngineStateChanged(EngineState previous, EngineState current);

		// Switches immediately: exits the current scene and Awakes (first time) / Inits
		// the new one. Do not call from inside a scene update; use RequestScene.
		void SetScene(const std::string& name);

		// Switches at the start of the next frame.
		void RequestScene(std::string name) { pendingScene = std::move(name); }

		// Resets the active scene (Exit + Init) at the start of the next frame.
		void RequestReload() { pendingReload = true; }

		void ReloadActiveScene();

		// Device-loss recovery: exits the active scene and destroys every loaded instance (they
		// hold GPU handles of the old renderer). RebuildScenes then makes fresh instances from
		// the catalog and enters the named scene (else the startup scene).
		void ReleaseScenes();
		void RebuildScenes(const std::string& activeName);

		// How long a frame may spend on what the active scene still has to load. With 0 (the
		// default, for tools and tests) all of it is done at the start of the next frame.
		// What the project's content still reads (SceneContent::GetPendingCount).
		std::size_t GetPendingContentCount() const;

		void SetLoadingBudget(double seconds) { loadingBudget = seconds; }

		bool IsLoading() const { return activeScene && !activeScene->GetLoader().IsDone(); }

		float GetLoadingProgress() const { return activeScene ? activeScene->GetLoader().GetProgress() : 1.0f; }

		// What is being done.
		const std::string& GetLoadingText() const;

		std::shared_ptr<Scene>& GetActiveScene() { return activeScene; }

		const std::shared_ptr<Scene>& GetActiveScene() const { return activeScene; }

		SceneId GetActiveSceneId() const { return activeSceneId; }

		std::string GetActiveSceneName() const;

		SceneId FindSceneId(std::string_view name) const;

		std::vector<std::string> GetSceneNames() const;

		std::uint64_t GetReloadCount() const { return reloadCount; }

		// Another number each time a scene is entered, the same one again included.
		std::uint64_t GetEnterCount() const { return enterCount; }

		bool DispatchCommand(std::string_view command) const { return services.DispatchCommand && services.DispatchCommand(command); }

	  private:

		struct LoadedScene
		{
			SceneId Id;
			std::shared_ptr<Scene> Instance;
			bool Awakened = false;
		};

		void AddLoaded(const std::string& name, std::shared_ptr<Scene> scene);

		void InjectServices(Scene& scene);

		int ActivateLoaded(LoadedScene& loaded, const std::string& name);

		void ExitActive();

		template <typename Work> void Guard(const Work& work);

		std::map<std::string, LoadedScene> scenes;
		SceneCatalog sceneCatalog;
		BehaviorRegistry behaviorRegistry;
		std::string startupSceneName;

		std::shared_ptr<Scene> activeScene = nullptr;
		SceneId activeSceneId{};
		std::uint64_t nextSceneId = 1;
		std::uint64_t reloadCount = 0;
		std::uint64_t enterCount = 0;
		double loadingBudget = 0.0;

		std::string pendingScene;
		bool pendingReload = false;
		bool awake = false;

		SceneServices services{};
		FailureHandler onFailure;

	};

} // namespace Engine
