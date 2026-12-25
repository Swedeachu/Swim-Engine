#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"
#include "Tests/Suites/Engine/HeadlessEngine.h"

#include "Engine/Components/Tags.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/GameCode.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace Engine;

// A game's own scenes, commands and files, as the editor and an exported game use them.
namespace
{

	class PlainScene : public Scene
	{

	  public:

		using Scene::Scene;

	};

	void AddPlain(SceneSystem& scenes)
	{
		scenes.RegisterSceneType("Plain",
			[](const std::string& name)
			{
				return std::make_shared<PlainScene>(name);
			});
	}

	EntityRecord MakeRecord(std::uint64_t id, std::uint64_t parent, std::string name, std::string component = {})
	{
		EntityRecord record;
		record.Id = id;
		record.Parent = parent;
		record.Name = std::move(name);

		if (!component.empty())
		{
			ComponentRecord made;
			made.Type = std::move(component);
			record.Components.push_back(std::move(made));
		}

		return record;
	}

} // namespace

SWIM_TEST("GameCode", "ComesAndGoes")
{
	Swim::Tests::HeadlessEngine engine(AddPlain, "Plain");
	SWIM_REQUIRE(engine.Started());
	auto& scenes = *engine->GetSceneSystem();
	auto& commands = *engine->GetCommandRegistry();
	std::vector<bool> ends;
	TypeRegistry types;
	types.SetModule("Game");
	types.SceneClass<PlainScene>("GameMenu");
	types.Commands(
		[](Swim::Commands::CommandRegistry& registry)
		{
			registry.AddString("game_volume", "5", "", "Game", Swim::Commands::VariableFlags::Saved);
			registry.Register("game_go", [](const std::vector<std::string>&) {});
		});
	types.AtEnd(
		[&](bool forGood)
		{
			ends.push_back(forGood);
		});
	const auto names = commands.GetNames();
	GameCode code;
	code.Publish(types, scenes, commands, nullptr);
	SWIM_CHECK(code.HasScenes());
	SWIM_CHECK(commands.FindVariable("game_volume") != nullptr);
	SWIM_CHECK(engine.Command("game_volume 9"));

	// Its scene runs, and cannot be taken away while it does.
	scenes.RequestScene("GameMenu");
	SWIM_CHECK(engine.Tick(2));
	SWIM_CHECK(engine.Scene().GetName() == "GameMenu");
	SWIM_CHECK(!scenes.RemoveSceneType("GameMenu"));
	code.End();
	SWIM_CHECK((ends == std::vector<bool>{ false }));
	scenes.RequestScene("Plain");
	SWIM_CHECK(engine.Tick(2));

	code.Withdraw();
	SWIM_CHECK((ends == std::vector<bool>{ false, true }));
	SWIM_CHECK(!code.HasScenes());
	SWIM_CHECK(commands.GetNames() == names);

	// The next build of it finds what the player had set.
	code.Publish(types, scenes, commands, nullptr);
	SWIM_REQUIRE(commands.FindVariable("game_volume") != nullptr);
	SWIM_CHECK(commands.FindVariable("game_volume")->ToString() == "9");

	// Taken out of the registry, nothing of the module is left to publish.
	code.Withdraw();
	types.RemoveModule("Game");
	code.Publish(types, scenes, commands, nullptr);
	SWIM_CHECK(!code.HasScenes() && commands.GetNames() == names);
}

// The program ends while a scene of the game runs: its code is taken out while there is something to
// take it out of, and leaving the block afterwards does nothing more.
SWIM_TEST("GameCode", "EndsWithTheEngine")
{
	std::vector<std::string> order;
	TypeRegistry types;
	types.SetModule("Game");
	types.SceneClass<PlainScene>("GameMenu");
	types.Commands(
		[](Swim::Commands::CommandRegistry& registry)
		{
			registry.AddString("game_volume", "5", "", "Game", Swim::Commands::VariableFlags::Saved);
		});
	types.AtEnd(
		[&](bool forGood)
		{
			order.push_back(forGood ? "for good" : "stopped");
		});
	Swim::Tests::HeadlessEngine engine(AddPlain, "Plain");
	SWIM_REQUIRE(engine.Started());
	GameCode code;
	code.Publish(types, *engine->GetSceneSystem(), *engine->GetCommandRegistry(), engine->GetLoadingScreen());
	engine->SetGameEnd(
		[&]
		{
			SWIM_CHECK(engine->GetCommandRegistry() && !engine->GetSceneSystem()->GetActiveScene());
			code.Withdraw();
		});
	engine->GetSceneSystem()->RequestScene("GameMenu");
	SWIM_CHECK(engine.Tick(2) && engine.Scene().GetName() == "GameMenu");
	SWIM_CHECK(engine->Exit() == 0);
	SWIM_CHECK((order == std::vector<std::string>{ "for good" }));
	SWIM_CHECK(!code.HasScenes());
}

SWIM_TEST("SceneSystem", "FailuresCanBeDealtWith")
{
	class BadScene : public PlainScene
	{

	  public:

		using PlainScene::PlainScene;

		void Update(double) override
		{
			throw std::runtime_error("a bug");
		}

	};

	Swim::Tests::HeadlessEngine engine(AddPlain, "Plain");
	SWIM_REQUIRE(engine.Started());
	auto& scenes = *engine->GetSceneSystem();
	scenes.RegisterSceneType("Bad",
		[](const std::string& name)
		{
			return std::make_shared<BadScene>(name);
		});
	std::string what;
	scenes.SetFailureHandler(
		[&](const std::string& text)
		{
			what = text;
			scenes.RequestScene("Plain");
			return true;
		});
	scenes.RequestScene("Bad");
	SWIM_CHECK(engine.Tick(3));
	SWIM_CHECK(what == "a bug" && engine.Scene().GetName() == "Plain");
	scenes.SetFailureHandler({});
}

SWIM_TEST("SceneInsert", "OnlyWhatIsWanted")
{
	Swim::Tests::HeadlessEngine engine(AddPlain, "Plain");
	SWIM_REQUIRE(engine.Started());
	TypeRegistry types;
	RegisterEngineTypes(types);
	SceneDocument document;
	document.Insert(MakeRecord(1, 0, "Group"));
	document.Insert(MakeRecord(2, 1, "Lamp", "Light"));
	document.Insert(MakeRecord(3, 0, "Marker"));
	EntityRecord off = MakeRecord(4, 0, "Off", "Light");
	off.Enabled = false;
	document.Insert(std::move(off));
	const auto count = [&]
	{
		int found = 0;

		for (const auto entity : engine.Scene().GetRegistry().view<EntityName>())
		{
			const std::string& name = engine.Scene().GetRegistry().get<EntityName>(entity).Value;
			SWIM_CHECK(name != "Marker" && name != "Off");
			found += name == "Group" || name == "Lamp" ? 1 : 0;
		}

		return found;
	};

	// The scene has entities of its own, with the numbers the file uses too.
	const auto own = engine.Scene().CreateEntity("Own");
	SWIM_CHECK(engine.Scene().GetSerializedEntityId(own).Value <= 4);
	SceneInsert insert;
	insert.Start(engine.Scene(), types, nullptr, document, IsSceneryRecord);
	insert.Update();

	for (const auto entity : engine.Scene().GetRegistry().view<EntityName>())
	{
		if (engine.Scene().GetRegistry().get<EntityName>(entity).Value == "Lamp")
		{
			const auto parent = engine.Scene().GetParent(entity);
			SWIM_REQUIRE(engine.Scene().IsValid(parent));
			SWIM_CHECK(engine.Scene().GetRegistry().get<EntityName>(parent).Value == "Group");
		}
	}

	SWIM_CHECK(!insert.IsEmpty() && insert.IsReady());
	SWIM_CHECK(count() == 2); // The lamp, and the group it is in.
	insert.Stop();
	SWIM_CHECK(engine.Tick());
	SWIM_CHECK(insert.IsEmpty() && count() == 0 && engine.Scene().IsValid(own));

	insert.Start(engine.Scene(), types, nullptr, document,
		[](const EntityRecord&)
		{
			return false;
		});
	SWIM_CHECK(insert.IsEmpty() && insert.IsReady());
}

SWIM_TEST("ProjectFiles", "FoldersInOrder")
{
	Swim::Tests::TemporaryFolder folder;

	for (const char* name : { "10_last.car", "2_second.car", "0_first.car", "note.txt" })
	{
		std::filesystem::create_directories(folder.Get() / "Assets" / "Cars");
		Swim::Platform::WriteFileAtomic(folder.Get() / "Assets" / "Cars" / name, std::string(name));
	}

	const auto files = ProjectFiles::FromFolder(folder.Get());
	SWIM_REQUIRE(files != nullptr);
	SWIM_CHECK((files->List("Assets/Cars", ".car") == std::vector<std::string>{ "Assets/Cars/0_first.car", "Assets/Cars/2_second.car", "Assets/Cars/10_last.car" }));
	SWIM_CHECK(files->List("Assets/None", ".car").empty());
	SWIM_CHECK(files->Read("Assets/Cars/2_second.car")->size() == 12);
	SWIM_CHECK(!files->Read("Assets/Cars/3.car"));
	SWIM_CHECK(GetFileNumber("Scenes/3_glacier.swimscene") == 3);
	SWIM_CHECK(GetFileNumber("Scenes/Menu.swimscene") == -1);
	SWIM_CHECK(ProjectFiles::FindProject("NoSuchProject") == nullptr);

	// Found from the program's folder and the working one upwards, by the project's file: a folder of
	// that name alone (a build tree has them) is not one.
	const auto here = std::filesystem::current_path();
	const auto deep = folder.Get() / "Build" / "Deep";
	std::filesystem::create_directories(deep);
	std::filesystem::create_directories(folder.Get() / "Build" / "Projects" / "SampleOfTheTests" / "Scenes");
	std::filesystem::create_directories(folder.Get() / "Projects" / "SampleOfTheTests" / "Scenes");
	Swim::Platform::WriteFileAtomic(folder.Get() / "Projects" / "SampleOfTheTests" / "SampleOfTheTests.swimproject", std::string("{}"));
	Swim::Platform::WriteFileAtomic(folder.Get() / "Projects" / "SampleOfTheTests" / "Scenes" / "Main.swimscene", std::string("x"));
	std::filesystem::current_path(deep);
	const auto sample = ProjectFiles::FindProject("SampleOfTheTests");
	std::filesystem::current_path(here);
	SWIM_REQUIRE(sample != nullptr);
	SWIM_CHECK(!sample->List("Scenes", ".swimscene").empty());
}
