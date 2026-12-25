#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/AssetRefs.h"
#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Editor/Core/Prefab.h"
#include "Editor/Core/Recovery.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>

using namespace Engine;
using namespace SwimEditor;

namespace
{

	const Value* FieldOf(const SceneDocument& document, std::uint64_t id, const char* type, const char* field)
	{
		const EntityRecord* record = document.Find(id);
		const ComponentRecord* component = record ? record->Find(type) : nullptr;
		return component ? FindField(component->Fields, field) : nullptr;
	}

	struct Fixture
	{
		Swim::Tests::TemporaryFolder Folder;
		TypeRegistry Types;
		EditSession Session;
		PrefabLibrary Library;
		std::uint64_t Root = 0;
		std::uint64_t Arm = 0;
		std::uint64_t Bulb = 0;

		Fixture() : Library(Folder.Get())
		{
			RegisterEngineTypes(Types);
			Session.Open({});
			Root = AddEntity(Session, MakeEntity("Lamp", { { 5, 0, 5 }, {}, glm::vec3(1) }));
			Arm = AddEntity(Session, MakeEntity("Arm", { { 0, 2, 0 }, {}, glm::vec3(1) }), Root);
			EntityRecord bulb = MakeEntity("Bulb", { { 0, 1, 0 }, {}, glm::vec3(1) });
			bulb.Components.push_back(MakeComponent(*Types.Find("Light")));
			Bulb = AddEntity(Session, std::move(bulb), Arm);
		}

		std::uint64_t Child(std::uint64_t root, const char* name) const
		{
			for (const std::uint64_t id : Session.GetDocument().GetSubtree(root))
			{
				if (Session.GetDocument().Find(id)->Name == name)
				{
					return id;
				}
			}

			return 0;
		}

		void Set(std::uint64_t id, const char* type, const char* field, Value value)
		{
			SetComponentField(Session, Types, std::array{ id }, type, field, value, false);
		}

		SceneDocument SaveAndLoad()
		{
			SceneDocument document = Session.GetDocument();
			Library.StoreOverrides(document);
			SaveSceneFile(Folder.Get() / "Scene.swimscene", document);
			auto loaded = LoadSceneFile(Folder.Get() / "Scene.swimscene");
			PrefabLibrary(Folder.Get()).Refresh(*loaded);
			return std::move(*loaded);
		}
	};

} // namespace

SWIM_TEST("Prefab", "InstancesFollowThePrefabAndKeepWhatTheyChanged")
{
	Fixture test;
	std::string error;
	SWIM_REQUIRE(CreatePrefab(test.Session, test.Library, test.Root, "Props/Lamp.swimprefab", &error));
	SWIM_CHECK(GetInstanceRoot(test.Session.GetDocument(), test.Bulb) == test.Root);
	SWIM_CHECK(GetOverrides(test.Library, test.Session.GetDocument(), test.Root).empty());
	SWIM_CHECK(GetOverrides(test.Library, test.Session.GetDocument(), test.Bulb).empty());
	SWIM_CHECK(!CreatePrefab(test.Session, test.Library, test.Bulb, "Other.swimprefab", &error)); // A part of one.

	const std::uint64_t second = PlacePrefab(test.Session, test.Library, "Props/Lamp.swimprefab", { { -3, 0, 0 }, { 0, 90, 0 }, glm::vec3(1) });
	SWIM_REQUIRE(second != 0);
	SWIM_CHECK(test.Session.GetDocument().GetSubtree(second).size() == 3);
	SWIM_CHECK(test.Session.GetDocument().Find(second)->Name == "Lamp 2");
	SWIM_CHECK(GetOverrides(test.Library, test.Session.GetDocument(), second).empty()); // Its place is its own business.

	// The second one gets a colour of its own, the first changes the prefab's strength.
	const std::uint64_t otherBulb = test.Child(second, "Bulb");
	test.Set(otherBulb, "Light", "Color", Value::MakeColor(1, 0, 0));
	SWIM_CHECK((GetOverrides(test.Library, test.Session.GetDocument(), otherBulb) == std::vector<std::string>{ "Light.Color" }));
	test.Set(test.Bulb, "Light", "Intensity", Value::MakeFloat(77));
	SWIM_REQUIRE(ApplyToPrefab(test.Session, test.Library, test.Root, &error));
	SWIM_CHECK(GetOverrides(test.Library, test.Session.GetDocument(), test.Bulb).empty());
	SWIM_CHECK(FieldOf(test.Session.GetDocument(), otherBulb, "Light", "Intensity")->AsNumber() == 77.0);
	SWIM_CHECK(FieldOf(test.Session.GetDocument(), otherBulb, "Light", "Color")->AsVector()[1] == 0.0f);

	// One field back.
	RevertOverride(test.Session, test.Library, otherBulb, "Light.Color");
	SWIM_CHECK(GetOverrides(test.Library, test.Session.GetDocument(), otherBulb).empty());
	SWIM_CHECK(FieldOf(test.Session.GetDocument(), otherBulb, "Light", "Color")->AsVector()[1] != 0.0f);
	test.Session.Undo();
	SWIM_CHECK(FieldOf(test.Session.GetDocument(), otherBulb, "Light", "Color")->AsVector()[1] == 0.0f);

	UnlinkPrefab(test.Session, second);
	SWIM_CHECK(GetInstanceRoot(test.Session.GetDocument(), otherBulb) == 0);
	SWIM_CHECK(test.Session.GetDocument().GetSubtree(second).size() == 3);
}

SWIM_TEST("Prefab", "ScenesOpenedLaterAreBroughtUpToDate")
{
	Fixture test;
	std::string error;
	SWIM_REQUIRE(CreatePrefab(test.Session, test.Library, test.Root, "Lamp.swimprefab", &error));
	const std::uint64_t second = PlacePrefab(test.Session, test.Library, "Lamp.swimprefab", {});
	const std::uint64_t otherBulb = test.Child(second, "Bulb");
	const std::uint64_t otherArm = test.Child(second, "Arm");
	test.Set(otherBulb, "Light", "Range", Value::MakeFloat(3));
	const std::uint64_t own = AddEntity(test.Session, MakeEntity("Fly"), otherArm); // Not of the prefab.
	SWIM_CHECK(test.SaveAndLoad().GetCount() == test.Session.GetDocument().GetCount());
	DeleteEntities(test.Session, std::array{ test.Child(test.Root, "Bulb") });
	SceneDocument stored = test.Session.GetDocument();
	test.Library.StoreOverrides(stored);
	SWIM_REQUIRE(SaveSceneFile(test.Folder.Get() / "Old.swimscene", stored));

	// Meanwhile the prefab loses its arm's name, and gains a foot and another strength.
	auto prefab = LoadSceneFile(test.Folder.Get() / "Lamp.swimprefab");
	SWIM_REQUIRE(prefab.has_value());
	SWIM_CHECK(GetPlacement(*prefab->Find(prefab->GetChildren(0).front())).Position == glm::vec3(0.0f)); // Where it stood is not kept.
	EntityRecord foot = MakeEntity("Foot");
	foot.Id = prefab->NewId();
	foot.Parent = prefab->GetChildren(0).front();
	prefab->Insert(foot);

	for (const auto& record : prefab->GetEntities())
	{
		if (auto* light = prefab->Find(record.Id)->Find("Light"))
		{
			SetField(light->Fields, "Intensity", Value::MakeFloat(12));
			SetField(light->Fields, "Range", Value::MakeFloat(99));
		}
	}

	SWIM_REQUIRE(SaveSceneFile(test.Folder.Get() / "Lamp.swimprefab", *prefab));
	auto opened = LoadSceneFile(test.Folder.Get() / "Old.swimscene");
	SWIM_REQUIRE(opened.has_value());
	SWIM_CHECK(PrefabLibrary(test.Folder.Get()).Refresh(*opened) > 0);
	SWIM_CHECK(FieldOf(*opened, otherBulb, "Light", "Intensity")->AsNumber() == 12.0);
	SWIM_CHECK(FieldOf(*opened, otherBulb, "Light", "Range")->AsNumber() == 3.0);
	SWIM_CHECK(opened->Find(own) != nullptr);
	std::size_t feet = 0;
	std::size_t bulbs = 0;

	for (const auto& record : opened->GetEntities())
	{
		feet += record.Name == "Foot" ? 1 : 0;
		bulbs += record.Name == "Bulb" ? 1 : 0;
	}

	SWIM_CHECK(feet == 2);
	SWIM_CHECK(bulbs == 1); // The one that was deleted stays away.
	SWIM_CHECK(PrefabLibrary(test.Folder.Get()).Refresh(*opened) == 0);

	// Without its file everything stays as it was saved.
	std::filesystem::remove(test.Folder.Get() / "Lamp.swimprefab");
	auto alone = LoadSceneFile(test.Folder.Get() / "Old.swimscene");
	const SceneDocument before = *alone;
	SWIM_CHECK(PrefabLibrary(test.Folder.Get()).Refresh(*alone) == 0);
	SWIM_CHECK(*alone == before);
}

SWIM_TEST("Prefab", "PrefabsInPrefabsAndLoops")
{
	Fixture test;
	std::string error;
	SWIM_REQUIRE(CreatePrefab(test.Session, test.Library, test.Root, "Lamp.swimprefab", &error));
	const std::uint64_t street = AddEntity(test.Session, MakeEntity("Street"));
	SWIM_REQUIRE(ReparentEntities(test.Session, std::array{ test.Root }, street));
	SWIM_REQUIRE(CreatePrefab(test.Session, test.Library, street, "Street.swimprefab", &error));
	const SceneDocument* prefab = test.Library.Get("Street.swimprefab");
	SWIM_REQUIRE(prefab != nullptr);
	SWIM_CHECK(prefab->GetCount() == 4);

	// The lamp in the street follows the lamp.
	auto lamp = LoadSceneFile(test.Folder.Get() / "Lamp.swimprefab");

	for (const auto& record : lamp->GetEntities())
	{
		if (auto* light = lamp->Find(record.Id)->Find("Light"))
		{
			SetField(light->Fields, "Intensity", Value::MakeFloat(500));
		}
	}

	SWIM_REQUIRE(SaveSceneFile(test.Folder.Get() / "Lamp.swimprefab", *lamp));
	EditSession other;
	other.Open({});
	PrefabLibrary fresh(test.Folder.Get());
	const std::uint64_t placed = PlacePrefab(other, fresh, "Street.swimprefab", {});
	SWIM_REQUIRE(placed != 0);
	bool found = false;

	for (const std::uint64_t id : other.GetDocument().GetSubtree(placed))
	{
		if (const Value* value = FieldOf(other.GetDocument(), id, "Light", "Intensity"))
		{
			found = value->AsNumber() == 500.0;
		}
	}

	SWIM_CHECK(found);

	// A file that contains itself ends.
	SceneDocument loop;
	EntityRecord record = MakeEntity("Loop");
	record.Id = loop.NewId();
	record.Components.push_back({ std::string(PrefabLinkType), 1,
		{ { "File", Value::MakeAsset("Loop.swimprefab") }, { "Source", Value::MakeInt(1) }, { "Root", Value::MakeEntity(1) } } });
	loop.Insert(record);
	SWIM_REQUIRE(SaveSceneFile(test.Folder.Get() / "Loop.swimprefab", loop));
	SWIM_CHECK(PrefabLibrary(test.Folder.Get()).Get("Loop.swimprefab") != nullptr);
}

SWIM_TEST("AssetRefs", "RenamingKeepsReferences")
{
	const Swim::Tests::TemporaryFolder temporary;
	std::string error;
	auto project = Project::Create(temporary.Get() / "Game", "Game", &error);
	SWIM_REQUIRE(project.has_value());
	const auto assets = project->GetAssetsFolder();
	std::filesystem::create_directories(assets / "Old");
	SWIM_REQUIRE(Swim::Platform::WriteFileAtomic(assets / "Old" / "A.png", std::string("x")));
	SWIM_REQUIRE(Swim::Platform::WriteFileAtomic(assets / "Old.png", std::string("y")));
	SWIM_REQUIRE(Swim::Platform::WriteFileAtomic(assets / "Red.swimmat", DumpFields({ { "BaseColorTexture", Value::MakeAsset("Old/A.png") } })));
	TypeRegistry types;
	RegisterEngineTypes(types);
	EditSession session;
	session.Open({});
	EntityRecord cube = MakeEntity("Cube");
	cube.Components.push_back(MakeComponent(*types.Find("Mesh")));
	SetField(cube.Components.back().Fields, "Material", Value::MakeAsset("Red.swimmat"));
	const std::uint64_t id = AddEntity(session, std::move(cube));
	SWIM_REQUIRE(SaveAll(*project, "Scenes/Main.swimscene", session, &error));

	AssetMove result;
	SWIM_REQUIRE(MoveAsset(*project, "Assets/Old", "Assets/New", result, &error));
	SWIM_CHECK((result.Files == std::vector<std::string>{ "Assets/Red.swimmat" }));
	SWIM_CHECK(FindField(*ParseFields(*Swim::Platform::ReadWholeTextFile(assets / "Red.swimmat")), "BaseColorTexture")->AsString() == "New/A.png");
	SWIM_CHECK(std::filesystem::exists(assets / "Old.png")); // Only begins alike.
	result = {};
	SWIM_REQUIRE(MoveAsset(*project, "Assets/Red.swimmat", "Assets/Materials/Blue.swimmat", result, &error));
	const auto scene = LoadSceneFile(project->Resolve("Scenes/Main.swimscene"));
	SWIM_CHECK(FieldOf(*scene, id, "Mesh", "Material")->AsString() == "Materials/Blue.swimmat");

	for (const auto& [from, to] : { std::pair{ "Assets/Gone.png", "Assets/X.png" }, std::pair{ "Assets/Old.png", "Scenes/Old.png" },
			 std::pair{ "Assets/New", "Assets/New/Deeper" }, std::pair{ "Assets/Old.png", "Assets/Materials/Blue.swimmat" }, std::pair{ "Assets/Old.png", "Assets/../../x.png" },
			 std::pair{ "Assets/Old.png", "Assets/Old.png" } })
	{
		error.clear();
		SWIM_CHECK(!MoveAsset(*project, from, to, result, &error));
		SWIM_CHECK(!error.empty());
	}

	// The open scene and its history go along.
	session.Begin("Edit");
	session.PutAsset("Red.swimmat", {}, { { "Metallic", Value::MakeFloat(1) } });
	session.Commit();
	session.MoveAssets([](ValueObject& fields) { MoveAssetPaths(fields, "Red.swimmat", "Blue.swimmat"); },
		[](const std::string& path) { return path == "Red.swimmat" ? std::string("Blue.swimmat") : path; });
	SWIM_CHECK(session.FindAsset("Blue.swimmat") != nullptr && session.FindAsset("Red.swimmat") == nullptr);
	SWIM_CHECK(FieldOf(session.GetDocument(), id, "Mesh", "Material")->AsString() == "Blue.swimmat");
	session.GoTo(0);
	session.GoTo(2);
	SWIM_CHECK(FieldOf(session.GetDocument(), id, "Mesh", "Material")->AsString() == "Blue.swimmat");
}

SWIM_TEST("EditSession", "ThousandsOfEntitiesAtOnce")
{
	EditSession session;
	session.Open({});
	session.Begin("Make");

	for (int i = 0; i < 6000; ++i)
	{
		AddEntity(session, MakeEntity("Cube " + std::to_string(i + 2)), i % 3 == 0 ? 0 : session.GetDocument().GetEntities()[static_cast<std::size_t>(i / 3 * 3)].Id);
	}

	session.Commit();
	const SceneDocument made = session.GetDocument();
	EntityIds all;

	for (const auto& record : made.GetEntities())
	{
		all.push_back(record.Id);
	}

	SWIM_CHECK(TopmostOf(made, all).size() == 2000);
	const EntityIds copies = DuplicateEntities(session, all);
	SWIM_CHECK(copies.size() == 2000 && session.GetDocument().GetCount() == 12000);
	std::unordered_set<std::string> names;

	for (const auto& record : session.GetDocument().GetEntities())
	{
		SWIM_CHECK(record.Parent != 0 || names.insert(record.Name).second);
	}

	session.Undo();
	SWIM_CHECK(session.GetDocument().GetEntities() == made.GetEntities());
	DeleteEntities(session, all);
	SWIM_CHECK(session.GetDocument().GetCount() == 0);
	session.Undo();
	SWIM_CHECK(session.GetDocument().GetEntities() == made.GetEntities());
	session.Redo();
	SWIM_CHECK(session.GetDocument().GetCount() == 0);
}

// A prefab with another one in it holds a copy of it in its file. Games read the files alone.
SWIM_TEST("Prefab", "FilesWithAPrefabInThemFollowItsFile")
{
	Fixture test;
	std::string error;
	SWIM_REQUIRE(CreatePrefab(test.Session, test.Library, test.Root, "Lamp.swimprefab", &error));
	const std::uint64_t street = AddEntity(test.Session, MakeEntity("Street", {}));
	PlacePrefab(test.Session, test.Library, "Lamp.swimprefab", {}, street);
	SWIM_REQUIRE(CreatePrefab(test.Session, test.Library, street, "Street.swimprefab", &error));

	// A scene, saved before the prefab changes, with a change of its own.
	const auto scenes = test.Folder.Get() / "Scenes";
	std::filesystem::create_directories(scenes);
	const std::uint64_t bulb = test.Child(test.Root, "Bulb");
	test.Set(bulb, "Light", "Range", Value::MakeFloat(3.0));
	SceneDocument scene = test.Session.GetDocument();
	test.Library.StoreOverrides(scene);
	SWIM_REQUIRE(SaveSceneFile(scenes / "One.swimscene", scene));
	SWIM_REQUIRE(SaveSceneFile(scenes / "Other.swimscene", SceneDocument()));

	auto lamp = LoadSceneFile(test.Folder.Get() / "Lamp.swimprefab");
	SWIM_REQUIRE(lamp.has_value());

	for (const EntityRecord& record : std::vector<EntityRecord>(lamp->GetEntities().begin(), lamp->GetEntities().end()))
	{
		if (record.Name == "Bulb")
		{
			SetField(lamp->Find(record.Id)->Find("Light")->Fields, "Intensity", Value::MakeFloat(77.0));
		}
	}

	SWIM_REQUIRE(SaveSceneFile(test.Folder.Get() / "Lamp.swimprefab", *lamp));
	const auto users = test.Library.UpdateUsers("Lamp.swimprefab");
	SWIM_REQUIRE(users.size() == 1);
	SWIM_CHECK(users.front() == "Street.swimprefab");
	const auto written = LoadSceneFile(test.Folder.Get() / "Street.swimprefab");
	SWIM_REQUIRE(written.has_value());
	int bulbs = 0;

	for (const EntityRecord& record : written->GetEntities())
	{
		if (record.Name == "Bulb")
		{
			++bulbs;
			const Value* intensity = FieldOf(*written, record.Id, "Light", "Intensity");
			SWIM_CHECK(intensity && intensity->AsNumber() == 77.0);
		}
	}

	SWIM_CHECK(bulbs == 1);

	// Scenes follow in their files too, but for what they changed themselves.
	SWIM_CHECK(test.Library.RefreshScenes(scenes, { "None.swimprefab" }).empty());
	const auto changed = test.Library.RefreshScenes(scenes, { "Lamp.swimprefab" });
	SWIM_REQUIRE(changed.size() == 1);
	SWIM_CHECK(changed.front() == "One.swimscene");
	const auto after = LoadSceneFile(scenes / "One.swimscene");
	SWIM_REQUIRE(after.has_value());
	const Value* intensity = FieldOf(*after, bulb, "Light", "Intensity");
	const Value* range = FieldOf(*after, bulb, "Light", "Range");
	SWIM_CHECK(intensity && intensity->AsNumber() == 77.0);
	SWIM_CHECK(range && range->AsNumber() == 3.0);
	SWIM_CHECK(test.Library.RefreshScenes(scenes).empty()); // Nothing is left to do.
}
