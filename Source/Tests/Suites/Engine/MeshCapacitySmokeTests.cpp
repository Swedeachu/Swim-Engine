// Thousands of distinct procedural meshes, textures and materials (many characters, each with
// its own body, skin and material) all become resident and draw: the last ones registered,
// past any old fixed capacity, are on screen. A pool that does fill up says so (a warning
// once and a stat), never leaves objects silently invisible.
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

	class CapacityScene : public Engine::Scene
	{

	  public:
		using Scene::Scene;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	// Strongly red pixels of the last captured frame.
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

	void RunCapacity(Engine::GraphicsBackend backend)
	{
		constexpr int Count = 6000;	  // Distinct meshes, well past 2048 and 4096.
		constexpr int Skinned = 1600; // Of those with their own texture and material, past 1024.
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-mesh-capacity-smoke";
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
		engine->GetSceneSystem()->RegisterSceneType<CapacityScene>("Capacity");
		engine->GetSceneSystem()->SetStartupScene("Capacity");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		const Engine::RenderServices& render = *scene.GetRenderServices();
		SWIM_REQUIRE(render.HasRenderer());
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 1.0f, 8.0f });

		Engine::MaterialDesc grey;
		grey.Name = "Capacity grey";
		grey.BaseColor = { 0.3f, 0.3f, 0.3f, 1.0f };
		const std::uint32_t greySet = render.Materials->Create(grey);
		std::vector<Engine::MeshLibrary::MeshHandle> handles;
		const std::vector<std::uint8_t> red = { 255, 20, 20, 255, 255, 20, 20, 255, 255, 20, 20, 255, 255, 20, 20, 255 };

		for (int i = 0; i < Count; ++i)
		{
			// Each its own small box (distinct sizes, so distinct assets), far behind the camera
			// except the last one, which sits in the middle of the view.
			const float size = 0.2f + 0.0001f * static_cast<float>(i);
			const auto mesh =
				render.Meshes->Register("Probe/capacity/" + std::to_string(i), Engine::ProceduralMeshes::MakeBox({ size, size, size }));
			handles.push_back(mesh);
			std::uint32_t set = greySet;

			if (i >= Count - Skinned)
			{
				const auto texture = render.Meshes->RegisterTexture("Probe/capacity/skin" + std::to_string(i), 2, 2, red, true, false);
				Engine::MaterialDesc skin;
				skin.Name = "Capacity skin " + std::to_string(i);
				skin.BaseColor = { 1.0f, 1.0f, 1.0f, 1.0f };
				skin.Emissive = { 3.0f, 3.0f, 3.0f };
				skin.EmissiveTexture = texture;
				skin.BaseColorTexture = texture;
				set = render.Materials->Create(skin);
			}

			const bool last = i == Count - 1;
			const glm::vec3 at = last ? glm::vec3(0.0f, 1.0f, 0.0f)
									  : glm::vec3(static_cast<float>(i % 100) * 2.0f - 100.0f, static_cast<float>(i / 100) * 2.0f, 60.0f);
			const entt::entity entity = scene.CreateEntity();
			scene.AddComponent(entity, Engine::Transform(at, glm::vec3(last ? 5.0f : 1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
			Engine::MeshRenderer renderer;
			renderer.Parts.push_back({ mesh, set });
			scene.AddComponent(entity, renderer);
		}

		int frames = 0;
		int redPixels = 0;

		for (; frames < 1200; ++frames)
		{
			SWIM_REQUIRE(engine->RequestCapture(folder / "frame.ppm"));
			SWIM_REQUIRE(engine->Tick());
			redPixels = RedPixels(*engine->GetRenderer());

			if (render.Meshes->GetResidentMeshCount() >= static_cast<std::uint32_t>(Count) && redPixels > 100)
			{
				break;
			}
		}

		const auto stats = render.Meshes->GetStats();
		std::printf("[capacity] %d frames: meshes %u (%u resident), textures %u (%u resident), materials %u, last one %d red pixels\n",
			frames, stats.Meshes, stats.ResidentMeshes, stats.Textures, stats.ResidentTextures, render.Materials->GetCount(), redPixels);
		SWIM_CHECK(stats.ResidentMeshes >= static_cast<std::uint32_t>(Count));
		SWIM_CHECK(stats.ResidentTextures >= static_cast<std::uint32_t>(Skinned));
		SWIM_CHECK(render.Meshes->IsResident(handles.back()));
		SWIM_CHECK(redPixels > 100); // The last one, with its own skin and material, draws.
		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	struct RegisterMeshCapacity
	{
		RegisterMeshCapacity()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "ThousandsOfMeshesTexturesAndMaterialsAllDraw", SWIM_TEST_LOCATION,
				+[]
				{
					RunCapacity(Engine::GraphicsBackend::Vulkan);
				} });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "ThousandsOfMeshesTexturesAndMaterialsAllDraw", SWIM_TEST_LOCATION,
				+[]
				{
					RunCapacity(Engine::GraphicsBackend::D3D12);
				} });
#endif
		}
	} registerMeshCapacity;

} // namespace
