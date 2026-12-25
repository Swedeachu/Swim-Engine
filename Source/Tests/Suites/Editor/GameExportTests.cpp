#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/GameExport.h"
#include "Editor/Core/Recovery.h"
#include "Editor/Core/ToolValues.h"
#include "Engine/Assets/ContentHash.h"
#include "Engine/IO/Pack.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <chrono>
#include <thread>

using namespace Engine;
using namespace SwimEditor;
using Swim::Platform::PathToUtf8;
using Swim::Tooling::Json;

namespace
{

	void Write(const std::filesystem::path& file, const std::string& text)
	{
		std::filesystem::create_directories(file.parent_path());
		Swim::Platform::WriteFileAtomic(file, text);
	}

	std::string ReadText(const std::filesystem::path& file)
	{
		return Swim::Platform::ReadWholeTextFile(file).value_or("");
	}

	struct Fixture
	{
		Swim::Tests::TemporaryFolder Folder;
		TypeRegistry Types;
		ExportSettings Settings;

		Fixture()
		{
			RegisterEngineTypes(Types);
			Settings.Project = *Project::Create(Folder.Get() / "Game", "My Game");
			Settings.Project.StartupFilm.clear(); // The engine's own, which is not here.
			Settings.Folder = Folder.Get() / "Out";
			Settings.Player = Folder.Get() / "Player.exe";
			Settings.Shaders = Folder.Get() / "Shaders";
			Settings.Fonts = Folder.Get() / "Fonts";

			for (const auto& type : Types.GetTypes())
			{
				Settings.Types[type->Name] = type->Kind == TypeCategory::Behavior;
			}

			Write(Settings.Player, "program");
			Write(Settings.Shaders / "A.spv", "shader");
			Write(Settings.Fonts / "Font.ttf", "font");
			Write(Settings.Project.GetAssetsFolder() / "Used.swimmat", DumpFields(Types.Find("Material")->GetDefaults()));
			Write(Settings.Project.GetAssetsFolder() / "Unused.swimmat", DumpFields(Types.Find("Material")->GetDefaults()));
			Write(Settings.Project.GetAssetsFolder() / "Data" / "Levels.json", "{}");
			EditSession session;
			session.Open({});
			EntityRecord cube = MakeEntity("Cube");
			cube.Components.push_back(MakeComponent(*Types.Find("Mesh")));
			SetField(cube.Components.back().Fields, "Material", Value::MakeAsset("Used.swimmat"));
			AddEntity(session, std::move(cube));
			Settings.Project.StartupScene = "Scenes/Main.swimscene";
			Settings.Project.Save();
			SaveAll(Settings.Project, "Scenes/Main.swimscene", session);
		}

		ExportResult Run()
		{
			GameExport exporter;
			exporter.Start(Settings);

			for (int i = 0; i < 3000; ++i)
			{
				if (auto result = exporter.TakeResult())
				{
					return *result;
				}

				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}

			return {};
		}
	};

} // namespace

SWIM_TEST("GameExport", "TakesOnlyWhatIsUsed")
{
	Fixture test;
	test.Settings.Project.AlwaysExport = { "Data", "Gone.txt" };
	const ExportResult result = test.Run();
	SWIM_REQUIRE(result.Ok);
	SWIM_CHECK(result.Scenes == 1);
	SWIM_CHECK((result.Unused == std::vector<std::string>{ "Unused.swimmat" }));
	SWIM_CHECK(result.Warnings.size() == 2); // No camera, and a file that does not exist.
	SWIM_CHECK(ReadText(test.Settings.Folder / "My Game.exe") == "program");
	SWIM_CHECK(ReadText(test.Settings.Folder / "Assets" / "Fonts" / "Font.ttf") == "font");
	std::string error;
	const auto pack = Swim::IO::PackReader::FromFile(test.Settings.Folder / "Game.swpk", &error);
	SWIM_REQUIRE(pack != nullptr);
	SWIM_CHECK(pack->Read("Scenes/Main.swimscene").has_value());
	SWIM_CHECK(pack->Read("Assets/Used.swimmat").has_value());
	SWIM_CHECK(pack->Read("Assets/Data/Levels.json").has_value());
	SWIM_CHECK(!pack->Read("Assets/Unused.swimmat").has_value());
	const auto bytes = *Swim::Platform::ReadWholeFile(test.Settings.Folder / "Game.swpk");
	const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	SWIM_CHECK(text.find(test.Folder.Get().filename().string()) == std::string::npos); // No path of this computer.
}

// Games open their interfaces by name, so no scene says which there are.
SWIM_TEST("GameExport", "TakesInterfacesAlong")
{
	Fixture test;
	const auto write = [&](const char* name, const char* type)
	{
		EditSession session;
		session.Open({});
		EntityRecord record = MakeEntity("Top");
		record.Components.push_back(MakeComponent(*test.Types.Find(type)));

		if (std::string_view(type) == "UI Element")
		{
			record.Components.push_back(MakeComponent(*test.Types.Find("UI Picture")));
			SetField(record.Components.back().Fields, "Image", Value::MakeAsset("Ui/None.png"));
		}

		AddEntity(session, std::move(record));
		std::filesystem::create_directories(test.Settings.Project.GetAssetsFolder() / "Ui");
		SWIM_REQUIRE(SaveSceneFile(test.Settings.Project.GetAssetsFolder() / "Ui" / name, session.GetDocument()));
	};
	write("Hud.swimprefab", "UI Element");
	write("Lamp.swimprefab", "Light");
	const ExportResult result = test.Run();
	SWIM_REQUIRE(result.Ok);
	// The picture it names is missed: it was looked for.
	SWIM_CHECK(std::any_of(result.Warnings.begin(), result.Warnings.end(), [](const std::string& warning) { return warning.find("Ui/None.png") != std::string::npos; }));
	const auto pack = Swim::IO::PackReader::FromFile(test.Settings.Folder / "Game.swpk", nullptr);
	SWIM_REQUIRE(pack != nullptr);
	SWIM_CHECK(pack->Read("Assets/Ui/Hud.swimprefab").has_value());
	SWIM_CHECK(!pack->Read("Assets/Ui/Lamp.swimprefab").has_value());
}

SWIM_TEST("GameExport", "NeverTouchesWhatItDidNotWrite")
{
	Fixture test;
	SWIM_REQUIRE(test.Run().Ok);
	Write(test.Settings.Folder / "Notes.txt", "mine");
	SWIM_CHECK(test.Run().Ok); // Again over its own.
	SWIM_CHECK(ReadText(test.Settings.Folder / "Notes.txt") == "mine");

	// Its own file, changed by somebody since.
	Write(test.Settings.Folder / "Assets" / "Fonts" / "Font.ttf", "better font");
	auto result = test.Run();
	SWIM_CHECK(!result.Ok && result.Problem.find("Font.ttf") != std::string::npos);
	SWIM_CHECK(ReadText(test.Settings.Folder / "Assets" / "Fonts" / "Font.ttf") == "better font");
	std::filesystem::remove(test.Settings.Folder / "Assets" / "Fonts" / "Font.ttf");

	// Another program of the game's name.
	test.Settings.Folder = test.Folder.Get() / "Other";
	Write(test.Settings.Folder / "My Game.exe", "someone else's");
	result = test.Run();
	SWIM_CHECK(!result.Ok);
	SWIM_CHECK(ReadText(test.Settings.Folder / "My Game.exe") == "someone else's");
	SWIM_CHECK(!std::filesystem::exists(test.Settings.Folder / "Game.swpk"));

	// A list that names files outside of the folder deletes nothing there.
	test.Settings.Folder = test.Folder.Get() / "Out";
	Write(test.Folder.Get() / "Outside.txt", "outside");
	std::string list = ReadText(test.Settings.Folder / "Exported.json");
	const std::size_t at = list.find("\"Files\": [");
	SWIM_REQUIRE(at != std::string::npos);
	// With the right hashes, so that only the path speaks against it.
	const std::string outside = ReadText(test.Folder.Get() / "Outside.txt");
	const std::string hash = Swim::Assets::ComputeContentHash(std::as_bytes(std::span(outside))).ToHex();
	const auto place = test.Folder.Get() / "Outside.txt";

	for (const std::string& path : { std::string("../Outside.txt"), std::string("Assets/../../Outside.txt"), std::string("..\\\\Outside.txt"), PathToUtf8(place) })
	{
		list.insert(at + 10, "{\"Path\": \"" + path + "\", \"Hashes\": [\"" + hash + "\"]},");
	}

	Write(test.Settings.Folder / "Exported.json", list);
	SWIM_CHECK(test.Run().Ok);
	SWIM_CHECK(ReadText(place) == "outside");

	// What the game has no more goes, its own files only.
	std::filesystem::remove(test.Settings.Fonts / "Font.ttf");
	SWIM_CHECK(test.Run().Ok);
	SWIM_CHECK(!std::filesystem::exists(test.Settings.Folder / "Assets" / "Fonts" / "Font.ttf"));
	SWIM_CHECK(ReadText(test.Settings.Folder / "Notes.txt") == "mine");
}

SWIM_TEST("GameExport", "TakesTheEngineFilesAskedFor")
{
	Fixture test;
	const auto engine = test.Folder.Get() / "EngineAssets";
	Write(engine / "Textures" / "Surfaces" / "Road.png", "road");
	Write(engine / "Textures" / "Other.png", "other");
	test.Settings.EngineAssets = engine;
	test.Settings.Project.EngineAssets = { "Textures/Surfaces", "Textures/None", "../Out" };
	test.Settings.Project.OlderSettingsFolder = "Studio/Arcade";
	test.Settings.Project.OlderSettingsVariables = { "racer_", "volume" };
	SWIM_CHECK(test.Settings.Project.Save());
	SWIM_CHECK(Project::Load(test.Settings.Project.GetFile())->EngineAssets == test.Settings.Project.EngineAssets);
	SWIM_CHECK(Project::Load(test.Settings.Project.GetFile())->OlderSettingsFolder == "Studio/Arcade");
	SWIM_CHECK(Project::Load(test.Settings.Project.GetFile())->OlderSettingsVariables == test.Settings.Project.OlderSettingsVariables);
	const ExportResult result = test.Run();
	SWIM_REQUIRE(result.Ok);
	SWIM_CHECK(ReadText(test.Settings.Folder / "Assets" / "Textures" / "Surfaces" / "Road.png") == "road");
	SWIM_CHECK(!std::filesystem::exists(test.Settings.Folder / "Assets" / "Textures" / "Other.png"));
	SWIM_CHECK(result.Warnings.size() == 3); // No camera, and the two that are not there.
}

SWIM_TEST("GameExport", "TakesTheUpscalerAlongWhenAsked")
{
	Fixture test;
	test.Settings.Upscaling = test.Folder.Get() / "Streamline";
	Write(test.Settings.Upscaling / "sl.dll", "one");
	Write(test.Settings.Upscaling / "Upscaling" / "dlss.dll", "two");
	SWIM_REQUIRE(test.Run().Ok);
	SWIM_CHECK(!std::filesystem::exists(test.Settings.Folder / "Streamline"));
	test.Settings.Project.ExportUpscaling = true;
	SWIM_CHECK(test.Settings.Project.Save());
	SWIM_CHECK(Project::Load(test.Settings.Project.GetFile())->ExportUpscaling);
	SWIM_REQUIRE(test.Run().Ok);
	SWIM_CHECK(ReadText(test.Settings.Folder / "Streamline" / "Upscaling" / "dlss.dll") == "two");
}

SWIM_TEST("GameExport", "TakesTheStartupFilmAlong")
{
	Fixture test;
	test.Settings.EngineAssets = test.Folder.Get() / "EngineAssets";
	Write(test.Settings.EngineAssets / "Intro" / "Engine.mp4", "engine");
	test.Settings.Project.StartupFilm = "Intro/Engine.mp4";
	SWIM_CHECK(test.Settings.Project.Save());
	SWIM_CHECK(Project::Load(test.Settings.Project.GetFile())->StartupFilm == "Intro/Engine.mp4");
	const auto film = test.Settings.Folder / "Assets" / "Intro" / "Engine.mp4";
	SWIM_REQUIRE(test.Run().Ok);
	SWIM_CHECK(ReadText(film) == "engine");

	// The project's own comes first.
	Write(test.Settings.Project.GetAssetsFolder() / "Intro" / "Engine.mp4", "mine");
	SWIM_REQUIRE(test.Run().Ok);
	SWIM_CHECK(ReadText(film) == "mine");

	test.Settings.Project.StartupFilm = "Intro/None.mp4";
	const ExportResult without = test.Run();
	SWIM_REQUIRE(without.Ok);
	SWIM_CHECK(!std::filesystem::exists(film));
	SWIM_CHECK(without.Warnings.size() == 2); // No camera, and no film.
}

SWIM_TEST("GameExport", "OnlyPathsInItsFolder")
{
	for (const char* path : { "Game.swpk", "Assets/Fonts/Font.ttf", "Assets/..name/x", "a..b" })
	{
		SWIM_CHECK(IsPathInExport(path));
	}

	for (const char* path : { "", "..", "../x", "a/../b", "a/..", "/etc/passwd", "\\\\server\\share", "C:/Windows/x", "C:x", "file.txt:hidden" })
	{
		SWIM_CHECK(!IsPathInExport(path));
	}
}

SWIM_TEST("GameExport", "SaysWhatToDo")
{
	Fixture test;
	const auto folder = test.Settings.Folder;
	Write(test.Folder.Get() / "File", "a file, not a folder");
	test.Settings.Folder = test.Folder.Get() / "File" / "Out";
	auto result = test.Run();
	SWIM_CHECK(!result.Ok && result.Problem.find("Choose a folder") != std::string::npos);

	test.Settings.Folder = test.Settings.Project.GetAssetsFolder() / "Out";
	SWIM_CHECK(!test.Run().Ok);
	test.Settings.Folder = folder;
	const auto start = std::exchange(test.Settings.Project.StartupScene, "Scenes/Gone.swimscene");
	result = test.Run();
	SWIM_CHECK(!result.Ok && result.Problem.find("start scene") != std::string::npos);
	test.Settings.Project.StartupScene = start;
	const auto player = std::exchange(test.Settings.Player, "missing.exe");
	SWIM_CHECK(!test.Run().Ok);
	test.Settings.Player = player;
	SWIM_CHECK(!std::filesystem::exists(folder)); // None of them left anything.
	Write(test.Settings.Project.GetAssetsFolder() / "Used.swimmat", "{ broken");
	result = test.Run();
	SWIM_CHECK(!result.Ok && result.Problem.find("Used.swimmat") != std::string::npos);
	std::filesystem::remove(test.Settings.Project.GetAssetsFolder() / "Used.swimmat");
	result = test.Run();
	SWIM_CHECK(result.Ok); // Missing, but the game runs without it.
	SWIM_CHECK(std::any_of(result.Warnings.begin(), result.Warnings.end(), [](const std::string& text) { return text.find("Used.swimmat") != std::string::npos; }));
}

SWIM_TEST("ToolValues", "StrictAndHelpful")
{
	TypeRegistry types;
	RegisterEngineTypes(types);
	const TypeDesc& light = *types.Find("Light");
	ValueObject fields = light.GetDefaults();
	ApplyPlainJson(light, fields, Json::Parse(R"({ "Kind": "Spot", "Intensity": 12, "Color": [1, 0.5, 0] })"), {});
	SWIM_CHECK(FindField(fields, "Kind")->AsString() == "Spot");
	SWIM_CHECK(FindField(fields, "Intensity")->AsNumber() == 12.0);
	SWIM_CHECK(FindField(fields, "Color")->AsVector()[1] == 0.5f);
	SWIM_CHECK(ToPlainJson(fields)["Kind"].AsString() == "Spot");

	for (const char* wrong : { R"({ "Kind": "Lamp" })", R"({ "Intensity": "bright" })", R"({ "Color": [1, 2] })", R"({ "Brightness": 1 })", R"([1])" })
	{
		std::string message;

		try
		{
			ApplyPlainJson(light, fields, Json::Parse(wrong), {});
		}
		catch (const std::invalid_argument& error)
		{
			message = error.what();
		}

		SWIM_CHECK(!message.empty());
	}

	SWIM_CHECK(DescribeType(light, true)["fields"].Size() == light.Fields.size());
	SWIM_CHECK_THROWS(ReadNumbers(Json::Parse("[1, 2]"), 3, 3, "position"), std::invalid_argument);
}
