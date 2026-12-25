// A picture file that is read again (another scene opened in the editor, the file written anew) is
// still what interfaces draw: never the number of a texture that is on its way out, which would show
// as white and later as any other picture.
#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Engine/EngineConfig.h"
#include "Engine/IO/Pack.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/UiView.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Engine/SwimEngine.h"
#include "Tests/Fixtures/SmokeBackend.h"
#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"
#include "Tools/AssetCompiler/DevelopmentAssetPipeline.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

namespace
{

	using namespace Engine;

	class EmptyScene : public Scene
	{

	  public:
		using Scene::Scene;
	};

	// A game's files with one picture in them, as the editor would cook it.
	std::shared_ptr<const Swim::IO::PackReader> MakePack(const std::filesystem::path& folder, std::uint8_t red)
	{
		using namespace Swim::Assets;
		Swim::Tooling::Image image;
		image.Width = image.Height = 16;

		for (int i = 0; i < 16 * 16; ++i)
		{
			image.Rgba.insert(image.Rgba.end(), { red, 40, 20, 255 });
		}

		const auto source = folder / ("Sign" + std::to_string(red) + ".png");
		SWIM_REQUIRE(Swim::Tooling::WritePng(source, image));
		const std::string name = GetCookedName("Sign.png", CookUse::Color);
		const auto cooked = Swim::AssetCompiler::CookTextureSource(source, folder / (std::to_string(red) + ".sasset"), "Project/" + name,
			{ .ColorSpace = TextureColorSpace::SRgb, .Semantic = TextureSemantic::Color });
		SWIM_REQUIRE_MESSAGE(cooked.Error.empty(), cooked.Error);
		Swim::IO::PackWriter pack;
		pack.Add(name, JoinCooked({ cooked.Files, {} }));
		const auto file = folder / (std::to_string(red) + ".pack");
		const auto bytes = pack.Build();
		std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		return Swim::IO::PackReader::FromFile(file);
	}

	void ReadAgain(GraphicsBackend backend)
	{
		_putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR);
		Swim::Tests::TemporaryFolder folder;
		const auto assets = folder.Get() / "Assets";
		std::filesystem::create_directories(assets);
		TypeRegistry types;
		RegisterEngineTypes(types);

		// An interface of one picture.
		SwimEditor::EditSession session;
		session.Open({});
		EntityRecord record = SwimEditor::MakeEntity("Page", {});
		record.Components.push_back(SwimEditor::MakeComponent(*types.Find("UI Element")));
		record.Components.push_back(SwimEditor::MakeComponent(*types.Find("UI Picture")));
		record.Components.back().Fields = { { "Image", Value::MakeAsset("Sign.png") } };
		SwimEditor::AddEntity(session, std::move(record), 0);
		SaveSceneFile(assets / "Page.swimprefab", session.GetDocument());

		EngineConfig config;
		config.Graphics = backend;
		config.Present = PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<EmptyScene>("Empty");
		engine->GetSceneSystem()->SetStartupScene("Empty");
		SWIM_REQUIRE(engine->Start() == 0);
		{
			Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
			SceneContent content(types);
			content.SetServices(scene.GetRenderServices(), &scene.GetAssetSystem(), engine->GetJobSystem());
			content.SetPack(MakePack(folder.Get(), 200));
			UiLibrary& library = engine->GetUiLibrary();
			library.SetProject(ProjectFiles::FromFolder(folder.Get()), &types, &content);
			auto document = scene.GetRenderServices()->Ui->CreateDocument();
			UiView view(document, document->GetRoot(), library);
			SWIM_REQUIRE(view.Load("Assets/Page.swimprefab"));
			std::uint32_t kept = 0; // As game code does that asks until it has a number.

			const auto run = [&](int frames)
			{
				for (int i = 0; i < frames; ++i)
				{
					SWIM_REQUIRE(engine->Tick());
					content.Update(scene);
					view.Update(1.0f / 60.0f);

					if (const auto picture = kept == 0 ? content.GetPicture("Sign.png") : std::nullopt)
					{
						kept = picture->Texture;
					}

					std::this_thread::sleep_for(std::chrono::milliseconds(2)); // For the helpers that read.
				}
			};
			const auto drawn = [&]
			{
				document->Layout({ 320.0f, 180.0f });
				document->Update(0.0f);
				return document->GetVisual(view.Find("Page")).Image.Texture;
			};
			run(120);
			SWIM_REQUIRE(kept != 0);
			SWIM_CHECK_EQUAL(drawn(), kept);

			// Another scene is opened: everything is let go and asked for again. The numbers stay.
			for (int again = 0; again < 3; ++again)
			{
				library.Reload("");
				content.Clear();
				run(60);
				const auto picture = content.GetPicture("Sign.png");
				SWIM_REQUIRE(picture.has_value());
				SWIM_CHECK_EQUAL(picture->Texture, kept);
				SWIM_CHECK_EQUAL(picture->Width, 16u);
				SWIM_CHECK_EQUAL(drawn(), kept);
			}

			// The picture is another one: the interface follows it, though nobody told it.
			for (const std::uint8_t red : { std::uint8_t(90), std::uint8_t(30) })
			{
				content.SetPack(MakePack(folder.Get(), red));
				kept = 0;
				run(60);
				const auto picture = content.GetPicture("Sign.png");
				SWIM_REQUIRE(picture.has_value());
				SWIM_CHECK_EQUAL(kept, picture->Texture);
				SWIM_CHECK_EQUAL(drawn(), picture->Texture);
				run(20);
				SWIM_CHECK_EQUAL(content.GetPicture("Sign.png")->Texture, picture->Texture);
			}

			library.SetProject(nullptr, nullptr, nullptr);
			content.Clear();
		}
		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		engine.reset();
		_putenv_s("SWIM_SHADER_DIR", "");
	}

	struct RegisterReadAgain
	{
		RegisterReadAgain()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "PicturesThatAreReadAgainStayInInterfaces", SWIM_TEST_LOCATION,
				+[] { ReadAgain(GraphicsBackend::Vulkan); } });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "PicturesThatAreReadAgainStayInInterfaces", SWIM_TEST_LOCATION,
				+[] { ReadAgain(GraphicsBackend::D3D12); } });
#endif
		}
	} registerReadAgain;

} // namespace
