// An object moving across the view whose mesh is registered again under its name every few
// frames (a rebuilt or re-posed procedural mesh) is drawn in every frame: the replaced mesh
// keeps drawing until its replacement is resident, never nothing in between.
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

	class MoverScene : public Engine::Scene
	{

	  public:
		using Scene::Scene;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	// Strongly red pixels of the last captured frame (the mover is emissive red).
	int RedPixels(Engine::FrameRenderer& renderer)
	{
		const std::vector<std::uint8_t>& rgba = renderer.GetCapture();
		int red = 0;

		for (std::size_t p = 0; p + 3 < rgba.size(); p += 4)
		{
			red += rgba[p] > rgba[p + 1] + 60 && rgba[p] > rgba[p + 2] + 60 ? 1 : 0;
		}

		return red;
	}

	void RunMover(Engine::GraphicsBackend backend, int replaceEvery)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-mesh-replacement-smoke";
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
		engine->GetSceneSystem()->RegisterSceneType<MoverScene>("Mover");
		engine->GetSceneSystem()->SetStartupScene("Mover");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 1.0f, 8.0f });

		Engine::MaterialDesc material;
		material.Name = "Mover red";
		material.BaseColor = { 1.0f, 0.05f, 0.05f, 1.0f };
		material.Emissive = { 4.0f, 0.0f, 0.0f };
		const std::uint32_t set = render.Materials->Create(material);
		int revision = 0;
		const auto mesh = [&]
		{
			// A slightly different sphere each time, as a rebuilt mesh would be.
			return Engine::ProceduralMeshes::MakeSphere(0.6f, 24 + (revision++ % 4) * 4, 12);
		};
		const auto handle = render.Meshes->Register("Probe/mover", mesh());
		const entt::entity mover = scene.CreateEntity();
		scene.AddComponent(mover, Engine::Transform(glm::vec3(-3.0f, 1.0f, 0.0f), glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
		Engine::MeshRenderer renderer;
		renderer.Parts.push_back({ handle, set });
		scene.AddComponent(mover, renderer);

		// Until it is resident and drawn once.
		int warm = 0;

		for (; warm < 120; ++warm)
		{
			SWIM_REQUIRE(engine->RequestCapture(folder / "warm.ppm"));
			SWIM_REQUIRE(engine->Tick());

			if (RedPixels(*engine->GetRenderer()) > 20)
			{
				break;
			}
		}

		SWIM_REQUIRE(warm < 120);
		int missing = 0;
		int fewest = 1 << 30;

		for (int frame = 0; frame < 120; ++frame)
		{
			auto* transform = scene.GetRegistry().try_get<Engine::Transform>(mover);
			transform->SetPosition({ -3.0f + 6.0f * static_cast<float>(frame) / 119.0f, 1.0f, 0.0f });

			if (replaceEvery > 0 && frame % replaceEvery == 0)
			{
				render.Meshes->Register("Probe/mover", mesh());
			}

			SWIM_REQUIRE(engine->RequestCapture(folder / "frame.ppm"));
			SWIM_REQUIRE(engine->Tick());
			const int red = RedPixels(*engine->GetRenderer());
			fewest = std::min(fewest, red);

			if (red < 20)
			{
				++missing;
				std::printf("[mover] frame %d: %d red pixels\n", frame, red);
			}
		}

		std::printf("[mover] replace every %d: %d of 120 frames missing it, fewest %d red pixels\n", replaceEvery, missing, fewest);
		SWIM_CHECK_EQUAL(missing, 0);
		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	struct RegisterMeshReplacement
	{
		RegisterMeshReplacement()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "MovingObjectIsDrawnEveryFrame", SWIM_TEST_LOCATION,
				+[]
				{
					RunMover(Engine::GraphicsBackend::Vulkan, 0);
				} });
			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.Vulkan.Smoke", "MovingObjectWhoseMeshIsReplacedIsDrawnEveryFrame", SWIM_TEST_LOCATION,
					+[]
					{
						RunMover(Engine::GraphicsBackend::Vulkan, 3);
					} });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "MovingObjectIsDrawnEveryFrame", SWIM_TEST_LOCATION,
				+[]
				{
					RunMover(Engine::GraphicsBackend::D3D12, 0);
				} });
			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.D3D12.Smoke", "MovingObjectWhoseMeshIsReplacedIsDrawnEveryFrame", SWIM_TEST_LOCATION,
					+[]
					{
						RunMover(Engine::GraphicsBackend::D3D12, 3);
					} });
#endif
		}
	} registerMeshReplacement;

} // namespace
