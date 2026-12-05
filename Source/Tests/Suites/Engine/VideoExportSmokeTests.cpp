// An offline export end to end: a sphere crossing the frame, rendered frame by frame at the
// preset's size, converted on the GPU, read back and encoded to an mp4 (Media Foundation).
// Prints the measured export fps at 1080p and 4K.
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
#include "Engine/Systems/Video/VideoEncoder.h"
#include "Engine/Systems/Video/VideoExport.h"
#include "Engine/SwimEngine.h"
#include "Tests/Fixtures/SmokeBackend.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

namespace
{

	class ExportScene : public Engine::Scene
	{

	  public:
		using Scene::Scene;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	void RunExport(Engine::GraphicsBackend backend)
	{
		if (Engine::MediaFoundationEncoders().empty())
		{
			std::printf("[video export] no Media Foundation encoder: skipped\n");
			return;
		}

		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-video-export-smoke";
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
		config.Window.Width = 1280;
		config.Window.Height = 720;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<ExportScene>("Export");
		engine->GetSceneSystem()->SetStartupScene("Export");
		SWIM_REQUIRE(engine->Start() == 0);
		auto& scene = *engine->GetSceneSystem()->GetActiveScene();
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());
		auto& renderer = *engine->GetRenderer();
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 0.0f, 8.0f });

		Engine::MaterialDesc material;
		material.Name = "Export red";
		material.BaseColor = { 1.0f, 0.05f, 0.05f, 1.0f };
		material.Emissive = { 4.0f, 0.0f, 0.0f };
		const std::uint32_t set = render.Materials->Create(material);
		const auto handle = render.Meshes->Register("Probe/export", Engine::ProceduralMeshes::MakeSphere(0.6f, 32, 16));
		const entt::entity mover = scene.CreateEntity();
		scene.AddComponent(mover, Engine::Transform(glm::vec3(-3.0f, 0.0f, 0.0f), glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
		Engine::MeshRenderer meshRenderer;
		meshRenderer.Parts.push_back({ handle, set });
		scene.AddComponent(mover, meshRenderer);

		for (int i = 0; i < 10; ++i)
		{
			SWIM_REQUIRE(engine->Tick());
		}

		Engine::VideoExportDesc desc;
		desc.Renderer = &renderer;
		std::uint32_t prepared = 0;
		desc.Prepare = [&](const Engine::VideoExportFrame& frame, const Swim::Replay::ExportRequest&)
		{
			++prepared;
			const float x = -3.0f + 6.0f * static_cast<float>(frame.Time);
			scene.GetRegistry().try_get<Engine::Transform>(mover)->SetPosition({ x, 0.0f, 0.0f });
			return true;
		};
		bool finished = false;
		desc.Finished = [&](const Swim::Replay::ExportStatus&)
		{
			finished = true;
		};
		Engine::VideoExport exporter(desc);

		const auto presets = exporter.GetPresets();
		const auto run = [&](const char* id, double seconds, const char* file)
		{
			const auto it = std::find_if(presets.begin(), presets.end(),
				[&](const auto& p)
				{
					return p.Id == id;
				});
			SWIM_REQUIRE(it != presets.end());
			Swim::Replay::ExportRequest request;
			request.Preset = *it;
			request.Preset.Encoder = "auto";
			request.Preset.AudioCodec = "none";
			request.Preset.PrerollFrames = 2;
			request.Output = folder / file;
			request.Range = { 0.0, seconds };
			finished = false;
			const auto start = std::chrono::steady_clock::now();
			SWIM_REQUIRE(exporter.Start(request).empty());

			for (int i = 0; i < 4000 && exporter.IsRunning(); ++i)
			{
				exporter.Update();

				if (exporter.IsRunning())
				{
					SWIM_REQUIRE(engine->Tick());
				}
			}

			const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			const auto status = exporter.GetStatus();
			std::printf("[video export] %s %ux%u: %llu/%llu frames in %.2f s (%.1f fps overall, %.1f fps encoder), %s, state %s %s\n", id,
				request.Preset.Width, request.Preset.Height, static_cast<unsigned long long>(status.Frame),
				static_cast<unsigned long long>(status.Frames), wall, double(status.Frame) / std::max(wall, 1.0e-6), status.Fps,
				status.Encoder.c_str(), Swim::Replay::ToString(status.State), status.Error.c_str());
			SWIM_CHECK(finished);
			SWIM_CHECK(status.State == Swim::Replay::ExportState::Done);
			SWIM_CHECK_EQUAL(status.Frame, status.Frames);
			SWIM_CHECK(std::filesystem::file_size(request.Output, ignored) > 10000u);
			// The renderer is back at the window's size.
			SWIM_CHECK(!renderer.GetSceneSize().has_value());
		};

		run("youtube-1080p60", 2.0, "export-1080p.mp4");
		run("vertical-1080x1920-60", 1.0, "export-vertical.mp4"); // A profile and level set.
		SWIM_CHECK(prepared > 0u);
		SWIM_CHECK_EQUAL(renderer.GetRenderDevice().GetValidationErrorCount(), 0u);
		engine.reset();

		if (!std::getenv("SWIM_KEEP_EXPORT_FRAMES"))
		{
			std::filesystem::remove_all(folder, ignored);
		}
	}

	struct RegisterVideoExport
	{
		RegisterVideoExport()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "VideoExportEncodesAnEdit", SWIM_TEST_LOCATION,
				+[]
				{
					RunExport(Engine::GraphicsBackend::Vulkan);
				} });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "VideoExportEncodesAnEdit", SWIM_TEST_LOCATION,
				+[]
				{
					RunExport(Engine::GraphicsBackend::D3D12);
				} });
#endif
		}
	} registerVideoExport;

} // namespace
