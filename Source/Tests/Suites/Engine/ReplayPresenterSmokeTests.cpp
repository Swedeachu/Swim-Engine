// A replay entity whose properties change every frame (animated parts) keeps its parts on every
// frame while the asynchronous cache trims, loads new assets for it or is emptied: drawn parts
// are never swapped for missing ones. A late entity gets its parts on the first Update after its
// assets are ready. A replay camera cut or seek from a bright view to a dim one shows the dim
// view at its steady brightness from the first frame (exposure snaps, it does not adapt).
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/EngineConfig.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Engine/Systems/Replay/Runtime/ReplayAssetCache.h"
#include "Engine/Systems/Replay/Runtime/SceneReplayPresenter.h"
#include "Engine/Systems/Replay/Runtime/SceneReplaySource.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/SwimEngine.h"
#include "Tests/Fixtures/SmokeBackend.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{

	class PresenterScene : public Engine::Scene
	{

	  public:
		using Scene::Scene;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	// Nodes 10.. with their own spheres from the start; nodes 20.. with other spheres from
	// frame 15 on (assets nobody asked for before then).
	class ArrivingSource : public Swim::Replay::IReplayCaptureSource
	{

	  public:
		explicit ArrivingSource(std::uint32_t count) : Count(count)
		{
			for (std::uint32_t i = 0; i < 2 * count; ++i)
			{
				const auto segments = 40 + i * 6;
				Meshes.push_back(Engine::ReplayAssets::EncodeMesh(Engine::ProceduralMeshes::MakeSphere(0.4f, segments, segments / 2)));
			}
		}

		void Capture(Swim::Replay::ReplayCapture& capture) override
		{
			for (std::uint32_t i = 0; i < 2 * Count; ++i)
			{
				if (i >= Count && Frame < 15)
				{
					continue;
				}

				Swim::Replay::NodeState& node = capture.Node((i < Count ? 10 : 20 - Count) + i);
				node.Kind = capture.Name("mesh");
				node.Pose.Position = { static_cast<float>(i % Count) * 1.2f - 1.2f, 1.0f, 0.0f };
				node.Assets = { capture.Asset(Swim::Replay::AssetKind::Mesh, "", Meshes[i]) };
			}

			++Frame;
		}

		std::uint32_t Count;
		int Frame = 0;
		std::vector<std::vector<std::uint8_t>> Meshes;
	};

	void RunKeepsParts(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-presenter-keeps-parts-smoke";
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
		std::filesystem::create_directories(folder);
		constexpr std::uint32_t Count = 3;

		{
			ArrivingSource source(Count);
			Swim::Replay::ReplayRecorder recorder;
			SWIM_REQUIRE(recorder.Start(folder / "a.swrp", {}));
			recorder.AddSource(source);

			for (int frame = 0; frame <= 20; ++frame)
			{
				recorder.Capture(frame * 0.1);
			}

			SWIM_REQUIRE(recorder.Stop());
		}

		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<PresenterScene>("Presenter");
		engine->GetSceneSystem()->SetStartupScene("Presenter");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		SWIM_REQUIRE(scene.GetRenderServices()->HasRenderer());
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 1.0f, 6.0f });

		Engine::ReplayAssetCacheDesc cacheDesc;
		cacheDesc.Render = *scene.GetRenderServices();
		cacheDesc.BudgetMs = 0.5; // A few frames per new mesh.
		auto cache = std::make_shared<Engine::ReplayAssetCache>(cacheDesc);
		Swim::Replay::ReplayPlayer player;
		Swim::Replay::ReplayPlayer later;
		SWIM_REQUIRE(player.Open(folder / "a.swrp"));
		SWIM_REQUIRE(later.Open(folder / "a.swrp"));
		player.Seek(0.5);
		later.Seek(2.0);
		Engine::SceneReplayPresenterDesc desc;
		desc.Scene = &scene;
		desc.Render = *scene.GetRenderServices();
		desc.Player = &player;
		desc.Cache = cache;
		auto presenter = std::make_unique<Engine::SceneReplayPresenter>(desc);
		player.ResetPresented();
		player.Present(*presenter);

		std::vector<Swim::Replay::NodeState> nodes;
		std::vector<std::vector<Swim::Replay::AssetId>> original;
		std::vector<Swim::Replay::AssetId> arriving; // Assets first used at frame 15.

		for (const Swim::Replay::NodeState& node : player.GetView().Nodes)
		{
			nodes.push_back(node);
			original.push_back(node.Assets);
		}

		for (const Swim::Replay::NodeState& node : later.GetView().Nodes)
		{
			if (node.Id >= 20 && !node.Assets.empty())
			{
				arriving.push_back(node.Assets[0]);
			}
		}

		SWIM_REQUIRE(nodes.size() == Count && arriving.size() == Count);
		const auto parts = [&](const Swim::Replay::NodeState& node)
		{
			const entt::entity entity = presenter->FindEntity(node.Id);
			const auto* renderer = scene.GetRegistry().try_get<Engine::MeshRenderer>(entity);
			return renderer ? renderer->Parts.size() : 0u;
		};

		for (int frame = 0; frame < 600 && presenter->GetStats().Late > 0; ++frame)
		{
			cache->Update();
			presenter->Update();
			SWIM_REQUIRE(engine->Tick());
		}

		SWIM_REQUIRE(presenter->GetStats().Late == 0);

		for (const Swim::Replay::NodeState& node : nodes)
		{
			SWIM_REQUIRE(parts(node) == 1u);
		}

		// 200 frames of property changes on every node, while the nodes switch to meshes that
		// are not loaded yet (frame 20), the cache trims, they switch back (frame 100), and the
		// cache is emptied under them (frame 150).
		const Swim::Replay::NameId swing = 0x7fff;
		int missing = 0;
		int appearedLate = 0; // Frames a late node's assets were ready before Update (checked drawn above).

		for (int frame = 0; frame < 200; ++frame)
		{
			if (frame % 25 == 0)
			{
				cache->Trim(0);
			}

			if (frame == 150)
			{
				cache->Release();
			}

			for (std::size_t i = 0; i < nodes.size(); ++i)
			{
				Swim::Replay::NodeState next = nodes[i];
				next.Set(swing, static_cast<float>(frame));

				if (frame == 20)
				{
					next.Assets = { arriving[i] };
				}
				else if (frame == 100)
				{
					next.Assets = original[i];
				}

				presenter->OnUpdate(next, nodes[i]);
				nodes[i] = std::move(next);

				// Straight after the change too, before the cache or the presenter update.
				if (parts(nodes[i]) != 1u)
				{
					++missing;
					std::printf("[keeps parts] frame %d node %zu has no parts after the change\n", frame, i);
				}
			}

			// Whatever is pending waits for something that will finish it.
			for (const Engine::ReplayAssetPending& pending : cache->DescribePending())
			{
				SWIM_CHECK_MESSAGE(pending.Reason.find("not queued") == std::string::npos, pending.Key.c_str());
				SWIM_CHECK_MESSAGE(pending.Reason.find("not on the worker") == std::string::npos, pending.Key.c_str());
			}

			// Ready now: drawn with that mesh by the next Update (no generation dependency).
			cache->Update();
			std::vector<bool> readyBefore;

			for (const Swim::Replay::NodeState& node : nodes)
			{
				readyBefore.push_back(cache->IsReady(player, node.Assets[0]));
			}

			const bool wasLate = presenter->GetStats().Late > 0;
			presenter->Update();

			for (std::size_t i = 0; i < nodes.size(); ++i)
			{
				if (parts(nodes[i]) != 1u)
				{
					++missing;
					std::printf("[keeps parts] frame %d node %zu has %zu parts\n", frame, i, parts(nodes[i]));
				}

				if (readyBefore[i])
				{
					const auto& renderer = scene.GetRegistry().get<Engine::MeshRenderer>(presenter->FindEntity(nodes[i].Id));
					SWIM_CHECK(!renderer.Parts.empty() &&
						renderer.Parts[0].Mesh.GetId().Value == cache->Mesh(player, nodes[i].Assets[0], false).GetId().Value);
				}
			}

			appearedLate += wasLate && readyBefore[0] ? 1 : 0;
			SWIM_REQUIRE(engine->Tick());
		}

		const Engine::SceneReplayPresenterStats stats = presenter->GetStats();
		std::printf("[keeps parts] missing %d, kept while loading %llu, dropped %llu, late resolved %llu, late %zu\n", missing,
			static_cast<unsigned long long>(stats.KeptWhileLoading), static_cast<unsigned long long>(stats.DroppedParts),
			static_cast<unsigned long long>(stats.LateResolved), stats.Late);
		SWIM_CHECK_EQUAL(missing, 0);
		SWIM_CHECK_EQUAL(stats.DroppedParts, 0u);
		SWIM_CHECK(stats.KeptWhileLoading >= 2u * Count); // The switch at 20 and the emptied cache at 150.
		SWIM_CHECK(appearedLate > 0);

		for (int frame = 0; frame < 600 && presenter->GetStats().Late > 0; ++frame)
		{
			cache->Update();
			presenter->Update();
			SWIM_REQUIRE(engine->Tick());
		}

		SWIM_CHECK_EQUAL(presenter->GetStats().Late, 0u);
		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		presenter.reset();
		cache->Release();
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	// Mean luma (0..255) of the last captured frame.
	double MeanLuma(Engine::FrameRenderer& renderer)
	{
		const std::vector<std::uint8_t>& rgba = renderer.GetCapture();
		double sum = 0.0;

		for (std::size_t p = 0; p + 3 < rgba.size(); p += 4)
		{
			sum += 0.2126 * rgba[p] + 0.7152 * rgba[p + 1] + 0.0722 * rgba[p + 2];
		}

		return rgba.empty() ? 0.0 : sum / static_cast<double>(rgba.size() / 4);
	}

	void RunCutExposure(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-presenter-cut-exposure-smoke";
		std::error_code ignored;
		std::filesystem::create_directories(folder, ignored);
		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<PresenterScene>("Presenter");
		engine->GetSceneSystem()->SetStartupScene("Presenter");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());

		// A: a glowing wall filling the view. B: a grey ball far away from it.
		Engine::MaterialDesc glow;
		glow.Name = "Cut glow";
		glow.BaseColor = { 1.0f, 1.0f, 1.0f, 1.0f };
		glow.Emissive = { 60.0f, 60.0f, 60.0f };
		Engine::MaterialDesc grey;
		grey.Name = "Cut grey";
		grey.BaseColor = { 0.4f, 0.4f, 0.4f, 1.0f };
		const auto add = [&](const char* name, const Engine::ProceduralMeshes::MeshData& mesh, std::uint32_t material, glm::vec3 at)
		{
			const entt::entity entity = scene.CreateEntity();
			scene.AddComponent(entity, Engine::Transform(at, glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
			Engine::MeshRenderer renderer;
			renderer.Parts.push_back({ render.Meshes->Register(name, mesh), material });
			scene.AddComponent(entity, renderer);
		};
		add("Probe/cut wall", Engine::ProceduralMeshes::MakeBox({ 30.0f, 30.0f, 0.5f }), render.Materials->Create(glow),
			{ 0.0f, 1.0f, 0.0f });
		add("Probe/cut ball", Engine::ProceduralMeshes::MakeSphere(1.0f), render.Materials->Create(grey), { 400.0f, 1.0f, 0.0f });

		Engine::SceneReplayPresenterDesc desc;
		desc.Scene = &scene;
		desc.Render = render;
		desc.Cameras = engine->GetCameraSystem();
		Engine::SceneReplayPresenter presenter(desc);
		const auto pose = [](float x, float z)
		{
			Swim::Replay::CameraPose camera;
			camera.Position = { x, 1.0f, z };
			camera.Fov = 60.0f;
			camera.Valid = true;
			return camera;
		};
		const auto frame = [&](const Swim::Replay::CameraPose& camera)
		{
			presenter.OnCamera(camera);
			SWIM_REQUIRE(engine->RequestCapture(folder / "frame.ppm"));
			SWIM_REQUIRE(engine->Tick());
			return MeanLuma(*engine->GetRenderer());
		};
		const auto settle = [&](float x, float z)
		{
			double luma = 0.0;

			// Small steps (no cuts) until the exposure has adapted.
			for (int i = 0; i < 300; ++i)
			{
				luma = frame(pose(x + 0.001f * static_cast<float>(i % 2), z));
			}

			return luma;
		};

		const double steadyA = settle(0.0f, 6.0f);
		const double steadyB = settle(400.0f, 6.0f);
		const std::uint64_t cutsBefore = presenter.GetStats().CameraCuts;
		std::printf("[cut exposure] steady A %.1f, steady B %.1f\n", steadyA, steadyB);
		SWIM_CHECK_EQUAL(cutsBefore, 2u); // The first pose, and the jump from A to B.

		// A camera cut inside a clip (the pose jumps), then a seek (Clear, then a new pose).
		const auto check = [&](const char* what, const std::function<void()>& jump)
		{
			settle(0.0f, 6.0f);
			jump();
			const double n = frame(pose(400.0f, 6.0f));
			const double n1 = frame(pose(400.0f, 6.0f));
			std::printf("[cut exposure] %s: frames N %.1f, N+1 %.1f (steady %.1f)\n", what, n, n1, steadyB);
			SWIM_CHECK_MESSAGE(n > steadyB * 0.7 && n < steadyB * 1.4, what);
			SWIM_CHECK_MESSAGE(n1 > steadyB * 0.7 && n1 < steadyB * 1.4, what);
		};
		check("cut",
			[]
			{
			});
		check("seek",
			[&]
			{
				presenter.Clear();
			});
		SWIM_CHECK(steadyB > 5.0); // Not black itself.
		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		presenter.Clear();
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	// A recorded part whose material parameters (tints, light factors) change 50 times is one
	// material asset in the recording and one cache entry at playback; every change applies
	// in place, with no late frame and no kept parts.
	void RunMaterialParameters(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-presenter-material-parameters-smoke";
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
		std::filesystem::create_directories(folder);
		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<PresenterScene>("Presenter");
		engine->GetSceneSystem()->SetStartupScene("Presenter");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());

		// Record: one textured part whose material is rewritten every frame.
		Engine::SceneReplaySourceDesc sourceDesc;
		sourceDesc.Scene = &scene;
		sourceDesc.Render = render;
		auto source = std::make_unique<Engine::SceneReplaySource>(sourceDesc);
		const std::vector<std::uint8_t> skin = { 200, 120, 80, 255, 180, 100, 60, 255, 200, 120, 80, 255, 180, 100, 60, 255 };
		Engine::MaterialDesc desc;
		desc.Name = "Lit skin";
		desc.BaseColorTexture = render.Meshes->RegisterTexture("Probe/lit skin", 2, 2, skin);
		const std::uint32_t set = render.Materials->Create(desc);
		const entt::entity body = scene.CreateEntity();
		scene.AddComponent(body, Engine::Transform(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
		Engine::MeshRenderer bodyRenderer;
		bodyRenderer.Parts.push_back({ render.Meshes->Register("Probe/lit body", Engine::ProceduralMeshes::MakeSphere(0.5f)), set });
		scene.AddComponent(body, bodyRenderer);
		constexpr int Changes = 50;
		const auto look = [](int i)
		{
			Engine::MaterialDesc d;
			d.Name = "Lit skin";
			const float light = 0.3f + 0.7f * static_cast<float>(i) / Changes;
			d.BaseColor = { light, light, light, 1.0f };
			d.Emissive = { i % 7 == 0 ? 0.6f : 0.0f, 0.0f, 0.0f }; // A hurt flash now and then.
			return d;
		};

		{
			Swim::Replay::ReplayRecorder recorder;
			SWIM_REQUIRE(recorder.Start(folder / "lit.swrp", {}));
			recorder.AddSource(*source);

			for (int i = 0; i <= Changes; ++i)
			{
				Engine::MaterialDesc d = look(i);
				d.BaseColorTexture = desc.BaseColorTexture;
				render.Materials->Update(set, d);
				recorder.Capture(i * 0.1);
			}

			SWIM_REQUIRE(recorder.Stop());
		}

		source.reset();
		scene.DestroyEntity(body);

		// One material asset in the recording.
		Swim::Replay::ReplayPlayer player;
		SWIM_REQUIRE(player.Open(folder / "lit.swrp"));
		int materialAssets = 0;

		for (Swim::Replay::AssetId id = 0; id < 64; ++id)
		{
			const Swim::Replay::AssetRecord* record = player.GetAsset(id);
			materialAssets += record && record->Kind == Swim::Replay::AssetKind::Material ? 1 : 0;
		}

		SWIM_CHECK_EQUAL(materialAssets, 1);

		// Play: settle once, then every change applies in place.
		Engine::ReplayAssetCacheDesc cacheDesc;
		cacheDesc.Render = render;
		auto cache = std::make_shared<Engine::ReplayAssetCache>(cacheDesc);
		Engine::SceneReplayPresenterDesc presenterDesc;
		presenterDesc.Scene = &scene;
		presenterDesc.Render = render;
		presenterDesc.Player = &player;
		presenterDesc.Cache = cache;
		auto presenter = std::make_unique<Engine::SceneReplayPresenter>(presenterDesc);
		player.Seek(0.0);
		player.ResetPresented();
		player.Present(*presenter);

		for (int frame = 0; frame < 600 && presenter->GetStats().Late > 0; ++frame)
		{
			cache->Update();
			presenter->Update();
			SWIM_REQUIRE(engine->Tick());
		}

		SWIM_REQUIRE(presenter->GetStats().Late == 0);
		const std::size_t entries = cache->GetCount();
		const std::uint64_t requested = cache->GetStats().Requested;
		int late = 0;
		int wrong = 0;

		for (int i = 1; i <= Changes; ++i)
		{
			player.Seek(i * 0.1);
			player.Present(*presenter);
			late += presenter->GetStats().Late > 0 ? 1 : 0;
			cache->Update();
			presenter->Update();
			SWIM_REQUIRE(engine->Tick());

			// The part draws this frame's parameters over the recorded texture.
			Swim::Replay::NodeId node = 0;

			for (const auto& state : player.GetView().Nodes)
			{
				node = state.Assets.size() > 1 ? state.Id : node;
			}

			const auto* drawn = scene.GetRegistry().try_get<Engine::MeshRenderer>(presenter->FindEntity(node));
			const Engine::MaterialDesc* material =
				drawn && !drawn->Parts.empty() ? render.Materials->Find(drawn->Parts[0].MaterialSet) : nullptr;
			const Engine::MaterialDesc expected = look(i);
			wrong += !material || material->BaseColor != expected.BaseColor || material->Emissive != expected.Emissive ||
					!material->BaseColorTexture.IsValid()
				? 1
				: 0;
		}

		const Engine::SceneReplayPresenterStats stats = presenter->GetStats();
		std::printf("[material parameters] assets %d, entries %zu -> %zu, late %d, wrong %d, kept %llu, in place %llu, variants %zu\n",
			materialAssets, entries, cache->GetCount(), late, wrong, static_cast<unsigned long long>(stats.KeptWhileLoading),
			static_cast<unsigned long long>(stats.MaterialUpdatesInPlace), stats.MaterialVariants);
		SWIM_CHECK_EQUAL(cache->GetCount(), entries);
		SWIM_CHECK_EQUAL(cache->GetStats().Requested, requested);
		SWIM_CHECK_EQUAL(late, 0);
		SWIM_CHECK_EQUAL(wrong, 0);
		SWIM_CHECK_EQUAL(stats.KeptWhileLoading, 0u);
		SWIM_CHECK(stats.MaterialUpdatesInPlace >= static_cast<std::uint64_t>(Changes - 2));
		SWIM_CHECK(stats.MaterialVariants <= 1u);
		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		presenter.reset();
		cache->Release();
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	// 2000 nodes sharing one cube, in a row going away from the camera.
	class CrowdSource : public Swim::Replay::IReplayCaptureSource
	{

	  public:
		static constexpr std::uint32_t Count = 2000;

		static glm::vec3 Position(std::uint32_t i)
		{
			return { static_cast<float>(i % 40) * 0.3f - 6.0f, static_cast<float>(i / 40) * 0.3f, -0.1f * static_cast<float>(i) };
		}

		CrowdSource() : Mesh(Engine::ReplayAssets::EncodeMesh(Engine::ProceduralMeshes::MakeBox({ 0.1f, 0.1f, 0.1f }))) {}

		void Capture(Swim::Replay::ReplayCapture& capture) override
		{
			const Swim::Replay::AssetId mesh = capture.Asset(Swim::Replay::AssetKind::Mesh, "", Mesh);

			for (std::uint32_t i = 0; i < Count; ++i)
			{
				Swim::Replay::NodeState& node = capture.Node(1 + i);
				node.Kind = capture.Name("mesh");
				const glm::vec3 at = Position(i);
				node.Pose.Position = { at.x, at.y, at.z };
				node.Assets = { mesh };
			}
		}

		std::vector<std::uint8_t> Mesh;
	};

	// A cold present of a big scene under an add budget: spread over frames, nearest first,
	// and every node drawn within a bounded number of frames.
	void RunAddBudget(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-presenter-add-budget-smoke";
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
		std::filesystem::create_directories(folder);

		{
			CrowdSource source;
			Swim::Replay::ReplayRecorder recorder;
			SWIM_REQUIRE(recorder.Start(folder / "crowd.swrp", {}));
			recorder.AddSource(source);
			recorder.Capture(0.0);
			recorder.Capture(0.1);
			SWIM_REQUIRE(recorder.Stop());
		}

		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<PresenterScene>("Presenter");
		engine->GetSceneSystem()->SetStartupScene("Presenter");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		SWIM_REQUIRE(scene.GetRenderServices()->HasRenderer());
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 1.0f, 6.0f });

		Engine::ReplayAssetCacheDesc cacheDesc;
		cacheDesc.Render = *scene.GetRenderServices();
		auto cache = std::make_shared<Engine::ReplayAssetCache>(cacheDesc);
		Swim::Replay::ReplayPlayer player;
		SWIM_REQUIRE(player.Open(folder / "crowd.swrp"));
		player.Seek(0.0);
		Engine::SceneReplayPresenterDesc desc;
		desc.Scene = &scene;
		desc.Render = *scene.GetRenderServices();
		desc.Player = &player;
		desc.Cameras = engine->GetCameraSystem();
		desc.Cache = cache;
		desc.AddBudgetMs = 0.5; // Small enough that this cheap scene still takes several frames.
		auto presenter = std::make_unique<Engine::SceneReplayPresenter>(desc);

		using Clock = std::chrono::steady_clock;
		auto start = Clock::now();
		player.ResetPresented();
		player.Present(*presenter);
		const double presentMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
		SWIM_CHECK_EQUAL(presenter->GetStats().QueuedAdds, std::size_t{ CrowdSource::Count });
		SWIM_CHECK(presenter->FindEntity(1) == entt::null);

		double worst = 0.0;
		int frames = 0;
		bool nearestFirst = false;

		while ((presenter->GetStats().QueuedAdds > 0 || presenter->GetStats().Late > 0) && frames < 1200)
		{
			cache->Update();
			start = Clock::now();
			presenter->Update();
			worst = std::max(worst, std::chrono::duration<double, std::milli>(Clock::now() - start).count());

			if (frames == 0)
			{
				// Every node created so far is nearer the camera than every node still queued.
				const glm::vec3 eye = engine->GetCameraSystem()->GetCamera().GetPosition();
				float created = 0.0f;
				float queued = 1.0e30f;

				for (std::uint32_t i = 0; i < CrowdSource::Count; ++i)
				{
					const float distance = glm::distance(CrowdSource::Position(i), eye);
					if (presenter->FindEntity(1 + i) != entt::null)
					{
						created = std::max(created, distance);
					}
					else
					{
						queued = std::min(queued, distance);
					}
				}

				nearestFirst = created > 0.0f && queued < 1.0e30f && created <= queued;
			}

			SWIM_REQUIRE(engine->Tick());
			++frames;
		}

		const auto stats = presenter->GetStats();
		std::printf("[add budget] present %.2f ms, %d frames to draw %u nodes, worst Update %.2f ms\n", presentMs, frames,
			CrowdSource::Count, worst);
		SWIM_CHECK(nearestFirst);
		SWIM_CHECK(frames > 1);	  // Spread over frames...
		SWIM_CHECK(frames < 600); // ...and all drawn within ten seconds, even on a loaded machine.
		SWIM_CHECK(worst < 16.0);
		SWIM_CHECK_EQUAL(stats.QueuedAdds, std::size_t{ 0 });
		SWIM_CHECK_EQUAL(stats.DeferredAdds, std::uint64_t{ CrowdSource::Count });
		SWIM_CHECK_EQUAL(stats.Added, std::uint64_t{ CrowdSource::Count });
		int drawn = 0;

		for (std::uint32_t i = 0; i < CrowdSource::Count; ++i)
		{
			const auto* renderer = scene.GetRegistry().try_get<Engine::MeshRenderer>(presenter->FindEntity(1 + i));
			drawn += renderer && renderer->Parts.size() == 1 ? 1 : 0;
		}

		SWIM_CHECK_EQUAL(drawn, static_cast<int>(CrowdSource::Count));

		// A seek re-presents into the queue, and Clear drops what is still queued.
		player.Seek(0.1);
		presenter->Clear();
		player.ResetPresented();
		player.Present(*presenter);
		SWIM_CHECK_EQUAL(presenter->GetStats().QueuedAdds, std::size_t{ CrowdSource::Count });
		presenter->Clear();
		SWIM_CHECK_EQUAL(presenter->GetStats().QueuedAdds, std::size_t{ 0 });
		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		presenter.reset();
		cache->Release();
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	struct RegisterPresenterKeepsParts
	{
		RegisterPresenterKeepsParts()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.Vulkan.Smoke", "ReplayEntitiesKeepTheirPartsWhileTheirAssetsLoad", SWIM_TEST_LOCATION,
					+[]
					{
						RunKeepsParts(Engine::GraphicsBackend::Vulkan);
					} });
			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.Vulkan.Smoke", "ReplayCameraCutsAndSeeksShowTheNewViewAtItsSteadyExposure", SWIM_TEST_LOCATION,
					+[]
					{
						RunCutExposure(Engine::GraphicsBackend::Vulkan);
					} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "ReplayMaterialParameterChangesApplyInPlace", SWIM_TEST_LOCATION,
				+[]
				{
					RunMaterialParameters(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "ReplayAddBudgetSpreadsABigSceneNearestFirst", SWIM_TEST_LOCATION,
				+[]
				{
					RunAddBudget(Engine::GraphicsBackend::Vulkan);
				} });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.D3D12.Smoke", "ReplayEntitiesKeepTheirPartsWhileTheirAssetsLoad", SWIM_TEST_LOCATION,
					+[]
					{
						RunKeepsParts(Engine::GraphicsBackend::D3D12);
					} });
			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.D3D12.Smoke", "ReplayCameraCutsAndSeeksShowTheNewViewAtItsSteadyExposure", SWIM_TEST_LOCATION,
					+[]
					{
						RunCutExposure(Engine::GraphicsBackend::D3D12);
					} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "ReplayMaterialParameterChangesApplyInPlace", SWIM_TEST_LOCATION,
				+[]
				{
					RunMaterialParameters(Engine::GraphicsBackend::D3D12);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "ReplayAddBudgetSpreadsABigSceneNearestFirst", SWIM_TEST_LOCATION,
				+[]
				{
					RunAddBudget(Engine::GraphicsBackend::D3D12);
				} });
#endif
		}
	} registerPresenterKeepsParts;

} // namespace
