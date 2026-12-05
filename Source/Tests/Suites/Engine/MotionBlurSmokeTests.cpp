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
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/SwimEngine.h"
#include "Tests/Fixtures/SmokeBackend.h"
#include "Tests/Framework/Test.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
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
			if (Mover != entt::null && Step != 0.0f)
			{
				X += Step;
				GetRegistry().try_get<Engine::Transform>(Mover)->SetPosition({ X, 0.0f, 0.0f });
			}
		}

		entt::entity Mover = entt::null;
		float X = -3.0f;
		float Step = 0.0f;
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
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "MotionBlurStreaksAMovingObject", SWIM_TEST_LOCATION,
				+[]
				{
					RunMotionBlur(Engine::GraphicsBackend::D3D12);
				} });
#endif
		}
	} registerMotionBlur;

} // namespace
