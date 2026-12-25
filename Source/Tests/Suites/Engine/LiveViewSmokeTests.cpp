// Live views on both backends: a screen in the scene and in its own view, resizing, taking
// turns, switching off and destroying one while frames that show it are in flight.
#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/EngineConfig.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/LiveViews.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/SwimEngine.h"
#include "Tests/Fixtures/SmokeBackend.h"
#include "Tests/Framework/Test.h"

#include <cstdlib>
#include <memory>

namespace
{

	class ScreenScene : public Engine::Scene
	{

	  public:

		using Scene::Scene;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	// A scene's code can be taken away as soon as another scene is the active one, also when the
	// renderer has not drawn that one yet.
	void RunSceneTypeGoes(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		auto& scenes = *engine->GetSceneSystem();
		scenes.RegisterSceneType<ScreenScene>("Screen");
		scenes.SetStartupScene("Screen");
		SWIM_REQUIRE(engine->Start() == 0);

		for (int round = 0; round < 3; ++round)
		{
			scenes.RegisterSceneType<ScreenScene>("Game");
			scenes.SetScene("Game");
			auto& game = *scenes.GetActiveScene();
			const auto cube = game.CreateEntity("Cube");
			game.AddComponent<Engine::Transform>(cube, Engine::Transform());
			game.AddComponent<Engine::MeshRenderer>(cube, Engine::MeshRenderer());
			SWIM_REQUIRE(engine->Tick() && engine->Tick());
			SWIM_CHECK(!scenes.RemoveSceneType("Game"));
			scenes.SetScene("Screen");
			SWIM_CHECK(scenes.RemoveSceneType("Game"));
			SWIM_REQUIRE(engine->Tick() && engine->Tick());
		}
	}

	void RunLiveViews(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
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
		engine->GetSceneSystem()->RegisterSceneType<ScreenScene>("Screen");
		engine->GetSceneSystem()->SetStartupScene("Screen");
		SWIM_REQUIRE(engine->Start() == 0);
		auto* renderer = engine->GetRenderer();
		SWIM_REQUIRE(renderer != nullptr);
		auto& scene = *engine->GetSceneSystem()->GetActiveScene();
		auto* views = Engine::GetLiveViews(scene.GetRenderServices());
		SWIM_REQUIRE(views != nullptr);
		SWIM_CHECK(views->List().empty());
		engine->GetCameraSystem()->GetCamera().LookAt({ 0.0f, 1.0f, 4.0f }, { 0.0f, 1.0f, 0.0f });

		Engine::LiveViewDesc desc;
		desc.Width = 256;
		desc.Height = 144;
		desc.Interval = 1;
		const auto first = views->Create(desc);
		const auto second = views->Create(desc);
		SWIM_REQUIRE(views->IsValid(first) && views->IsValid(second));
		Engine::LiveViewCamera camera;
		camera.Position = { 0.0f, 1.5f, 6.0f };
		camera.LookAt({ 0.0f, 1.0f, 0.0f });
		views->SetCamera(first, camera);

		// A lit cube wearing the first view's picture, inside that view's own sight.
		Engine::MaterialDesc screen;
		screen.Name = "Live view test screen";
		screen.Unlit = true;
		screen.Emissive = { 1.0f, 1.0f, 1.0f };
		screen.EmissiveView = first;
		const auto material = renderer->GetMaterials().Create(screen);
		const auto cube = scene.CreateEntity("Screen");
		scene.AddComponent<Engine::Transform>(cube, Engine::Transform({ 0.0f, 1.0f, 0.0f }, glm::vec3(1.5f)));
		Engine::MeshRenderer mesh;
		mesh.Parts.push_back({ .Mesh = renderer->GetMeshes().Get(Engine::BuiltinMesh::Cube), .MaterialSet = material });
		scene.AddComponent<Engine::MeshRenderer>(cube, mesh);
		const auto sun = scene.CreateEntity("Sun");
		scene.AddComponent<Engine::Transform>(sun, Engine::Transform({ 0.0f, 9.0f, 0.0f }, glm::vec3(1.0f), glm::quat(glm::vec3(-1.0f, 0.4f, 0.0f))));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Intensity = 5.0f;
		light.CastShadows = true;
		scene.AddComponent<Engine::Light>(sun, light);
		std::uint64_t frames = renderer->GetStats().Frame;
		const auto tick = [&](int count)
		{
			for (int i = 0; i < count; ++i)
			{
				SWIM_REQUIRE(engine->Tick());
				++frames;
			}
		};
		const auto pictures = [&](Engine::LiveViewHandle view)
		{
			for (const auto& info : views->List())
			{
				if (info.Handle == view)
				{
					return info.Pictures;
				}
			}

			return std::uint64_t{ 0 };
		};
		SWIM_CHECK(!views->GetImage(first).Ready);
		tick(12);
		SWIM_CHECK(views->GetImage(first).Ready);
		SWIM_CHECK(!views->GetImage(second).Ready); // It has no camera yet.

		// Two take turns, one a frame.
		views->SetCamera(second, camera, true);
		tick(4);
		const auto before = pictures(first) + pictures(second);
		const auto firstBefore = pictures(first);
		tick(20);
		SWIM_CHECK(views->GetImage(second).Ready);
		const auto drawn = pictures(first) + pictures(second) - before;
		SWIM_CHECK(drawn >= 18 && drawn <= 21);
		SWIM_CHECK(pictures(first) - firstBefore >= 8 && pictures(first) - firstBefore <= 12);

		// Off: the picture stays, nothing is drawn.
		views->SetEnabled(second, false);
		tick(3);
		const auto resting = pictures(second);
		tick(5);
		SWIM_CHECK_EQUAL(pictures(second), resting);
		SWIM_CHECK(views->GetImage(second).Ready);

		// Another size while the screen shows it.
		views->Resize(first, 192, 192);
		tick(8);
		SWIM_CHECK_EQUAL(views->GetImage(first).Width, 192u);
		SWIM_CHECK(views->GetImage(first).Ready);

		// Gone under the screen: it goes black, every frame still renders.
		SWIM_CHECK(views->Destroy(first));
		SWIM_CHECK(!views->Destroy(first));
		SWIM_CHECK(!views->GetImage(first).Ready);
		tick(8);

		for (int i = 0; i < 12; ++i)
		{
			const auto brief = views->Create(desc);
			views->SetCamera(brief, camera);
			tick(1);
			SWIM_CHECK(views->Destroy(brief));
		}

		SWIM_CHECK(views->Destroy(second));
		tick(6);
		SWIM_CHECK(views->List().empty());
		SWIM_CHECK_EQUAL(renderer->GetStats().Frame, frames);
		SWIM_CHECK_EQUAL(renderer->GetRenderDevice().GetValidationErrorCount(), 0u);
		engine.reset();
	}

	struct RegisterLiveViews
	{
		RegisterLiveViews()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "LiveViewsFillScreensAndTakeTurns", SWIM_TEST_LOCATION,
				+[]
				{
					RunLiveViews(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "SceneTypeGoesBeforeTheNextIsDrawn", SWIM_TEST_LOCATION,
				+[]
				{
					RunSceneTypeGoes(Engine::GraphicsBackend::Vulkan);
				} });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "LiveViewsFillScreensAndTakeTurns", SWIM_TEST_LOCATION,
				+[]
				{
					RunLiveViews(Engine::GraphicsBackend::D3D12);
				} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "SceneTypeGoesBeforeTheNextIsDrawn", SWIM_TEST_LOCATION,
				+[]
				{
					RunSceneTypeGoes(Engine::GraphicsBackend::D3D12);
				} });
#endif
		}
	};

	const RegisterLiveViews registerLiveViews;

} // namespace
