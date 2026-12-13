// A fast emissive sphere crossing a 1080p frame: per-pixel motion blur (RenderSettings::
// MotionBlur) streaks it along its motion, sub-frame accumulation (Subframes) renders, and the
// blur's GPU passes are timed.
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/EngineConfig.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Renderer/Runtime/SceneViewports.h"
#include "Engine/Systems/Renderer/Lights/GpuLightBuffer.h"
#include "Engine/Systems/Renderer/Particles/ParticleSystem.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/SwimEngine.h"
#include "Tests/Fixtures/SmokeBackend.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{

	// Moves the mover by Step each update: transform changes count only inside the frame.
	class BlurScene : public Engine::Scene
	{

	  public:
		using Scene::Scene;

		void Update(double) override
		{
			if (OnUpdate)
			{
				OnUpdate();
			}

			if (Mover != entt::null && Step != 0.0f)
			{
				X += Step;
				GetRegistry().try_get<Engine::Transform>(Mover)->SetPosition({ X, 0.0f, 0.0f });
			}
		}

		entt::entity Mover = entt::null;
		float X = -3.0f;
		float Step = 0.0f;
		std::function<void()> OnUpdate;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	// Columns of the captured frame's middle row where red clearly leads (the sphere and its streak).
	int RedWidth(Engine::FrameRenderer& renderer)
	{
		const std::vector<std::uint8_t>& rgba = renderer.GetCapture();
		const std::uint32_t width = renderer.GetCaptureWidth();
		const std::uint32_t row = renderer.GetCaptureHeight() / 2;
		int red = 0;

		for (std::uint32_t x = 0; x < width; ++x)
		{
			const std::size_t p = (std::size_t(row) * width + x) * 4;

			if (p + 2 < rgba.size() && rgba[p] > rgba[p + 1] + 25 && rgba[p] > rgba[p + 2] + 25)
			{
				++red;
			}
		}

		return red;
	}

	void RunMotionBlur(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-motion-blur-smoke";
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
		config.Window.Width = 1920;
		config.Window.Height = 1080;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<BlurScene>("Blur");
		engine->GetSceneSystem()->SetStartupScene("Blur");
		SWIM_REQUIRE(engine->Start() == 0);
		auto& scene = dynamic_cast<BlurScene&>(*engine->GetSceneSystem()->GetActiveScene());
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());
		auto& renderer = *engine->GetRenderer();
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 0.0f, 8.0f });
		renderer.GetSettings().AntiAliasing = Engine::AntiAliasingMode::Taa;
		renderer.GetSettings().TemporalAntiAliasing = true;

		Engine::MaterialDesc material;
		material.Name = "Blur red";
		material.BaseColor = { 1.0f, 0.05f, 0.05f, 1.0f };
		material.Emissive = { 4.0f, 0.0f, 0.0f };
		const std::uint32_t set = render.Materials->Create(material);
		const auto handle = render.Meshes->Register("Probe/blur", Engine::ProceduralMeshes::MakeSphere(0.6f, 32, 16));
		const entt::entity mover = scene.CreateEntity();
		scene.AddComponent(mover, Engine::Transform(glm::vec3(-3.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
		Engine::MeshRenderer meshRenderer;
		meshRenderer.Parts.push_back({ handle, set });
		scene.AddComponent(mover, meshRenderer);
		scene.Mover = mover;

		int warm = 0;

		for (; warm < 120; ++warm)
		{
			SWIM_REQUIRE(engine->RequestCapture(folder / "warm.ppm"));
			SWIM_REQUIRE(engine->Tick());

			if (RedWidth(renderer) > 10)
			{
				break;
			}
		}

		SWIM_REQUIRE(warm < 120);
		// About 40 pixels a frame at 1080p.
		scene.Step = 0.3f;
		const auto step = [&](const char* capture)
		{
			if (capture)
			{
				SWIM_REQUIRE(engine->RequestCapture(folder / capture));
			}

			SWIM_REQUIRE(engine->Tick());
		};

		for (int i = 0; i < 5; ++i)
		{
			step(i == 4 ? "sharp.ppm" : nullptr);
		}

		const int sharp = RedWidth(renderer);
		auto& blur = renderer.GetSettings().MotionBlur;
		blur.Enabled = true;
		blur.Exposure = 1.0f;
		blur.MaxBlur = 128.0f;

		for (int i = 0; i < 5; ++i)
		{
			step(i == 4 ? "blurred.ppm" : nullptr);
		}

		const int blurred = RedWidth(renderer);
		std::printf("[motion blur] red row width: sharp %d px, blurred %d px\n", sharp, blurred);
		SWIM_CHECK(blurred > sharp + 15);

		double cost = 0.0;

		for (const auto& pass : renderer.GetStats().GpuPasses)
		{
			if (pass.Name.find("MotionBlur") != std::string::npos)
			{
				std::printf("[motion blur]   %s %.3f ms\n", pass.Name.c_str(), pass.Milliseconds);
				cost += pass.Milliseconds;
			}
		}

		std::printf("[motion blur] 1920x1080, %u samples: %.3f ms (timings %s)\n", blur.Samples, cost,
			renderer.GetStats().GpuTimingsAvailable ? "available" : "unavailable");

		// Four sub-frames a frame, each blurred over its own quarter.
		blur.Exposure = 0.25f;
		auto& subframes = renderer.GetSettings().Subframes;
		subframes.Count = 4;
		const auto start = renderer.GetStats().Frame;

		for (std::uint32_t i = 0; i < 8; ++i)
		{
			subframes.Index = i % 4;
			step(i == 7 ? "subframes.ppm" : nullptr);
		}

		SWIM_CHECK_EQUAL(renderer.GetStats().Frame, start + 8);
		SWIM_CHECK(RedWidth(renderer) > sharp + 15);
		subframes.Count = 1;

		// The worst case: the camera turns (the sky moves with turns only), so every pixel takes the full gather.
		blur.Exposure = 1.0f;
		auto& camera = engine->GetCameraSystem()->GetCamera();
		const float yaw = camera.GetYaw();

		for (int i = 0; i < 4; ++i)
		{
			camera.SetYawPitch(yaw + 2.0f * float(i + 1), 0.0f);
			step(nullptr);
		}

		double pan = 0.0;

		for (const auto& pass : renderer.GetStats().GpuPasses)
		{
			pan += pass.Name.find("MotionBlur") != std::string::npos ? pass.Milliseconds : 0.0;
		}

		std::printf("[motion blur] 1920x1080, camera pan (every pixel blurred): %.3f ms\n", pan);
		blur.Enabled = false;
		step(nullptr);
		SWIM_CHECK_EQUAL(renderer.GetRenderDevice().GetValidationErrorCount(), 0u);
		engine.reset();
		if (!std::getenv("SWIM_KEEP_MOTION_BLUR_FRAMES"))
		{
			std::filesystem::remove_all(folder, ignored);
		}
	}

	// Steady frames (a moving object, the same passes and resources) reuse the compiled graph
	// instead of compiling it again, and the reuse is cheap.
	void RunGraphReuse(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = false;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 640;
		config.Window.Height = 360;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<BlurScene>("Blur");
		engine->GetSceneSystem()->SetStartupScene("Blur");
		SWIM_REQUIRE(engine->Start() == 0);
		auto& scene = dynamic_cast<BlurScene&>(*engine->GetSceneSystem()->GetActiveScene());
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());
		auto& renderer = *engine->GetRenderer();
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 0.0f, 8.0f });

		Engine::MaterialDesc material;
		material.Name = "Reuse grey";
		const std::uint32_t set = render.Materials->Create(material);
		const auto handle = render.Meshes->Register("Probe/reuse", Engine::ProceduralMeshes::MakeSphere(0.6f, 16, 8));
		const entt::entity mover = scene.CreateEntity();
		scene.AddComponent(mover, Engine::Transform(glm::vec3(-3.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
		Engine::MeshRenderer meshRenderer;
		meshRenderer.Parts.push_back({ handle, set });
		scene.AddComponent(mover, meshRenderer);
		scene.Mover = mover;
		scene.Step = 0.01f;

		for (int i = 0; i < 60; ++i)
		{
			SWIM_REQUIRE(engine->Tick());
		}

		const auto missesBefore = renderer.GetStats().GraphCompileMisses;
		int reused = 0;
		double compile = 0.0;
		const int frames = 30;

		for (int i = 0; i < frames; ++i)
		{
			SWIM_REQUIRE(engine->Tick());
			const auto& stats = renderer.GetStats();
			reused += stats.GraphCompileReused ? 1 : 0;

			for (const auto& phase : stats.CpuPhases)
			{
				if (phase.Name == "Graph compile")
				{
					compile += phase.Milliseconds;
				}
			}
		}

		const auto& stats = renderer.GetStats();
		std::printf("[graph reuse] %d of %d frames reused, %llu new misses, %llu hits in all, compile %.4f ms a frame\n", reused, frames,
			static_cast<unsigned long long>(stats.GraphCompileMisses - missesBefore), static_cast<unsigned long long>(stats.GraphCompileHits),
			compile / frames);
		SWIM_CHECK_EQUAL(reused, frames);
		SWIM_CHECK_EQUAL(stats.GraphCompileMisses, missesBefore);
	}

	// The frame recorded on several command lists by job workers looks exactly like the frame
	// recorded on one (RenderSettings::RecordingLists), with validation on.
	void RunParallelRecording(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-parallel-recording-smoke";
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
		config.Window.Width = 640;
		config.Window.Height = 360;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<BlurScene>("Blur");
		engine->GetSceneSystem()->SetStartupScene("Blur");
		SWIM_REQUIRE(engine->Start() == 0);
		auto& scene = dynamic_cast<BlurScene&>(*engine->GetSceneSystem()->GetActiveScene());
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());
		auto& renderer = *engine->GetRenderer();
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 0.0f, 8.0f });
		renderer.GetSettings().AntiAliasing = Engine::AntiAliasingMode::Off;

		Engine::MaterialDesc material;
		material.Name = "Parallel red";
		material.BaseColor = { 1.0f, 0.1f, 0.1f, 1.0f };
		const std::uint32_t set = render.Materials->Create(material);
		const auto handle = render.Meshes->Register("Probe/parallel", Engine::ProceduralMeshes::MakeSphere(0.8f, 24, 12));

		for (int i = 0; i < 5; ++i)
		{
			const entt::entity entity = scene.CreateEntity();
			scene.AddComponent(entity,
				Engine::Transform(glm::vec3(-3.0f + 1.5f * float(i), 0.0f, 0.0f), glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
			Engine::MeshRenderer meshRenderer;
			meshRenderer.Parts.push_back({ handle, set });
			scene.AddComponent(entity, meshRenderer);
		}

		const auto capture = [&](std::uint32_t lists, const char* name)
		{
			renderer.GetSettings().RecordingLists = lists;

			for (int i = 0; i < 30; ++i)
			{
				SWIM_REQUIRE(engine->Tick());
			}

			SWIM_REQUIRE(engine->RequestCapture(folder / name));
			SWIM_REQUIRE(engine->Tick());
			SWIM_REQUIRE(engine->Tick());
			return renderer.GetCapture();
		};

		const auto one = capture(1, "one.ppm");
		renderer.GetSettings().RecordingListMilliseconds = 0.0f; // Split even this small frame.
		const auto many = capture(4, "many.ppm");
		SWIM_CHECK(renderer.GetStats().RecordingLists > 1u);
		std::printf("[parallel recording] %zu bytes captured, lists %u\n", many.size(), renderer.GetStats().RecordingLists);
		SWIM_REQUIRE(!one.empty());
		SWIM_REQUIRE_EQUAL(one.size(), many.size());
		// Frame-indexed dither moves values by one step between frames; a missing pass or
		// barrier moves far more.
		int largest = 0;

		for (std::size_t i = 0; i < one.size(); ++i)
		{
			largest = std::max(largest, std::abs(int(one[i]) - int(many[i])));
		}

		std::printf("[parallel recording] largest channel difference %d\n", largest);
		SWIM_CHECK(largest <= 2);
	}

	// EngineConfig::PipelinedRendering: frame N renders on its job while frame N + 1 is
	// simulated. A still scene looks the same as unpipelined, and a change deferred from a
	// behaviour while the frame renders runs after that frame, within the same tick.
	void RunPipelinedRendering(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-pipelined-smoke";
		std::error_code ignored;
		std::filesystem::create_directories(folder, ignored);

		const auto render = [&](bool pipelined, bool defer, Engine::PipelinedGpuWait wait = Engine::PipelinedGpuWait::RenderJob)
		{
			Engine::EngineConfig config;
			config.Graphics = backend;
			config.Present = Engine::PresentMode::Headless;
			config.Render = true;
			config.Validation = true;
			config.Audio = Engine::AudioOutput::Off;
			config.PlatformInput = false;
			config.UserConfigFile.clear();
			config.FixedFrameDelta = 1.0 / 60.0;
			config.Window.Width = 640;
			config.Window.Height = 360;
			config.PipelinedRendering = pipelined;
			config.PipelinedWait = wait;
			auto engine = std::make_unique<Engine::SwimEngine>(config);
			engine->GetSceneSystem()->RegisterSceneType<BlurScene>("Blur");
			engine->GetSceneSystem()->SetStartupScene("Blur");
			SWIM_REQUIRE(engine->Start() == 0);
			auto& scene = dynamic_cast<BlurScene&>(*engine->GetSceneSystem()->GetActiveScene());
			const Engine::RenderServices& services = *scene.GetRenderServices();
			SWIM_REQUIRE(services.HasRenderer());
			auto& renderer = *engine->GetRenderer();
			engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 0.0f, 8.0f });
			renderer.GetSettings().AntiAliasing = Engine::AntiAliasingMode::Off;
			Engine::MaterialDesc material;
			material.Name = "Pipelined green";
			material.BaseColor = { 0.1f, 1.0f, 0.1f, 1.0f };
			const std::uint32_t set = services.Materials->Create(material);
			const auto handle = services.Meshes->Register("Probe/pipelined", Engine::ProceduralMeshes::MakeSphere(1.0f, 24, 12));
			const entt::entity entity = scene.CreateEntity();
			scene.AddComponent(entity, Engine::Transform(glm::vec3(-3.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
			Engine::MeshRenderer meshRenderer;
			meshRenderer.Parts.push_back({ handle, set });
			scene.AddComponent(entity, meshRenderer);
			int deferred = 0;
			int inFlight = 0;
			Engine::SceneViewportHandle kept;

			if (defer)
			{
				scene.OnUpdate = [&]
				{
					inFlight += engine->IsRenderInFlight() ? 1 : 0;
					const int before = deferred;
					services.DeferRender(
						[&]
						{
							++deferred;
						});
					// Pipelined, behind a rendering frame: not yet.
					SWIM_CHECK_EQUAL(deferred, engine->IsRenderInFlight() ? before : before + 1);
					// The libraries and settings are safe to call directly beside a rendering frame:
					// ids at once, the changes staged until it finishes. None of these changes the image.
					services.Materials->Update(set, material);
					Engine::MaterialDesc churn;
					churn.Name = "Pipelined churn";
					const std::uint32_t churnSet = services.Materials->GetOrCreate(churn);
					SWIM_CHECK_EQUAL(services.Materials->FindByName("Pipelined churn"), churnSet);
					const auto probe = services.Meshes->Register("Probe/churn", Engine::ProceduralMeshes::MakeSphere(0.5f, 8, 4));
					SWIM_CHECK(services.Meshes->Find("Probe/churn") == probe);
					services.Meshes->Unregister("Probe/churn");
					SWIM_CHECK(!services.Meshes->Find("Probe/churn").IsValid());
					// Scene viewports: handles at once, made, drawn and destroyed after the frame.
					auto& viewports = renderer.GetViewports();
					const auto churnViewport = viewports.Create({ 16, 16, true, "Pipelined churn" });
					SWIM_CHECK(viewports.IsValid(churnViewport));
					viewports.Draw(churnViewport, {});
					SWIM_CHECK(!viewports.IsIdle(churnViewport));
					SWIM_CHECK(viewports.Destroy(churnViewport));
					SWIM_CHECK(!viewports.IsValid(churnViewport));

					if (!kept)
					{
						kept = viewports.Create({ 16, 16, true, "Pipelined kept" });
					}

					SWIM_CHECK(viewports.IsValid(kept));
					viewports.Draw(kept, {});
					// Particles and lights lock: emitters and lights change directly (none of these is seen).
					Swim::Render::ParticleEmitterDesc emitter;
					emitter.Capacity = 16;
					emitter.Rate = 0.0f;
					const auto churnEmitter = renderer.GetParticles().TryCreateEmitter(emitter);
					SWIM_REQUIRE(churnEmitter.has_value());
					SWIM_CHECK(renderer.GetParticles().SetEmitting(*churnEmitter, false));
					SWIM_CHECK(renderer.GetParticles().Release(*churnEmitter));
					Swim::Render::LightDesc light;
					light.Intensity = 0.0f;
					const auto churnLight = renderer.GetLights().TryCreate(light);
					SWIM_REQUIRE(churnLight.has_value());
					light.Position = { 1.0f, 0.0f, 0.0f };
					SWIM_CHECK(renderer.GetLights().Update(*churnLight, light));
					SWIM_CHECK(renderer.GetLights().Release(*churnLight));
					// The glint, sky and overlay keep the latest value until the frame finishes.
					renderer.ClearOverlay();
					renderer.ClearSkyCubemap();
					SWIM_CHECK(!renderer.HasSkyCubemap());
					renderer.SetGlintTexture(static_cast<Swim::Rhi::TextureView*>(nullptr));
				};
			}

			// The sphere slides in over the first ticks, then stays: a pipelined frame must pick up
			// every simulated move (a frame behind), so both captures show it centred.
			for (int i = 0; i < 30; ++i)
			{
				const float x = i < 20 ? -3.0f + 0.15f * static_cast<float>(i + 1) : 0.0f;
				scene.GetRegistry().patch<Engine::Transform>(entity, [&](Engine::Transform& transform) { transform.SetPosition({ x, 0.0f, 0.0f }); });
				SWIM_REQUIRE(engine->Tick());
			}

			SWIM_REQUIRE(engine->RequestCapture(folder / (pipelined ? "pipelined.ppm" : "direct.ppm")));

			for (int i = 0; i < 3; ++i)
			{
				SWIM_REQUIRE(engine->Tick());
			}

			if (defer)
			{
				SWIM_CHECK_EQUAL(deferred, 33); // Every one ran by the end of its tick.
				SWIM_CHECK(inFlight >= 30);		// The frame was rendering beside the behaviours.
				scene.OnUpdate = {};
				auto& viewports = renderer.GetViewports();
				SWIM_CHECK(viewports.IsValid(kept));
				SWIM_CHECK(viewports.GetImage(kept).Texture != 0);
				SWIM_CHECK(viewports.Destroy(kept));
			}

			return renderer.GetCapture();
		};

		const auto direct = render(false, false);
		SWIM_REQUIRE(!direct.empty());

		// The GPU wait in the render job, before the launch and at the join: the same image.
		for (const auto wait : { Engine::PipelinedGpuWait::RenderJob, Engine::PipelinedGpuWait::BeforeLaunch, Engine::PipelinedGpuWait::AtJoin })
		{
			const auto pipelined = render(true, true, wait);
			SWIM_REQUIRE_EQUAL(direct.size(), pipelined.size());
			int largest = 0;

			for (std::size_t i = 0; i < direct.size(); ++i)
			{
				largest = std::max(largest, std::abs(int(direct[i]) - int(pipelined[i])));
			}

			std::printf("[pipelined rendering, wait %d] largest channel difference %d\n", int(wait), largest);
			SWIM_CHECK(largest <= 2);
		}
	}

	struct RegisterMotionBlur
	{
		RegisterMotionBlur()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "MotionBlurStreaksAMovingObject", SWIM_TEST_LOCATION,
				+[]
				{
					RunMotionBlur(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "ParallelRecordingMatchesOneList", SWIM_TEST_LOCATION,
				+[]
				{
					RunParallelRecording(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "PipelinedRenderingMatchesAndDefersChanges", SWIM_TEST_LOCATION,
				+[]
				{
					RunPipelinedRendering(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "SteadyFramesReuseTheCompiledGraph", SWIM_TEST_LOCATION,
				+[]
				{
					RunGraphReuse(Engine::GraphicsBackend::Vulkan);
				} });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "MotionBlurStreaksAMovingObject", SWIM_TEST_LOCATION,
				+[]
				{
					RunMotionBlur(Engine::GraphicsBackend::D3D12);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "ParallelRecordingMatchesOneList", SWIM_TEST_LOCATION,
				+[]
				{
					RunParallelRecording(Engine::GraphicsBackend::D3D12);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "PipelinedRenderingMatchesAndDefersChanges", SWIM_TEST_LOCATION,
				+[]
				{
					RunPipelinedRendering(Engine::GraphicsBackend::D3D12);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "SteadyFramesReuseTheCompiledGraph", SWIM_TEST_LOCATION,
				+[]
				{
					RunGraphReuse(Engine::GraphicsBackend::D3D12);
				} });
#endif
		}
	} registerMotionBlur;

} // namespace
