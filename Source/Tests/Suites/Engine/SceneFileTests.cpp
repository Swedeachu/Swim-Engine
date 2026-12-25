#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Transform.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Math/EulerAngles.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"
#include "Engine/Systems/SceneFile/SceneStreamer.h"
#include "Tests/Suites/Engine/HeadlessEngine.h"

#include <filesystem>
#include <fstream>
#include <limits>

using namespace Engine;

namespace
{

	enum class Mood
	{
		Calm,
		Cross,
	};

	struct Sample
	{
		bool On = true;
		int Count = 3;
		float Size = 0.5f;
		glm::vec3 Place{ 1.0f, 2.0f, 3.0f };
		glm::vec3 Tint{ 0.1f, 0.2f, 0.3f };
		std::string Text = "hello";
		Mood Feeling = Mood::Cross;
		AssetPath File{ "a/b.swimmat" };
		EntityRef Target{ 7 };
		std::vector<int> Numbers{ 1, 2, 3 };
	};

	void RegisterSample(TypeRegistry& types, std::uint32_t version = 1)
	{
		TypeOptions options;
		options.Version = version;
		options.Upgrade = [](std::uint32_t from, ValueObject& fields)
		{
			if (from < 2)
			{
				RenameField(fields, "Amount", "Count");
			}
		};
		types.Component<Sample>("Sample", options)
			.Field("On", &Sample::On)
			.Field("Count", &Sample::Count, { .Min = 0.0, .Max = 10.0 })
			.Field("Size", &Sample::Size)
			.Field("Place", &Sample::Place)
			.Field("Tint", &Sample::Tint, { .Flags = FieldFlags::Color })
			.Field("Text", &Sample::Text)
			.Field("Feeling", &Sample::Feeling, { .Choices = { "Calm", "Cross" } })
			.Field("File", &Sample::File)
			.Field("Target", &Sample::Target)
			.Field("Numbers", &Sample::Numbers);
	}

	class Watcher : public Behavior
	{

	  public:

		using Behavior::Behavior;

		int Steps = 0;
		float Speed = 1.0f;
		EntityRef Target;
		bool FoundTarget = false;

		int Init() override
		{
			FoundTarget = ResolveEntity(GetScene(), Target) != entt::null;
			return 0;
		}

		void Update(double) override { ++Steps; }

	};

	EntityRecord MakeRecord(std::uint64_t id, std::string name, std::uint64_t parent = 0, float x = 0.0f, float z = 0.0f)
	{
		EntityRecord record;
		record.Id = id;
		record.Parent = parent;
		record.Name = std::move(name);
		ComponentRecord transform{ "Transform", 1, {} };
		SetField(transform.Fields, "Position", Value::MakeVec3(x, 0.0f, z));
		record.Components.push_back(std::move(transform));
		return record;
	}

	// Every kind of value, awkward numbers, unknown data and a child before its parent.
	SceneDocument MakeDocument()
	{
		SceneDocument document;
		document.Name = "T\xC3\xA4st";
		document.CellSize = 32.0f;
		document.Settings.Components.push_back({ "Sky", 1, { { "Intensity", Value::MakeFloat(0.1) } } });
		document.Insert(MakeRecord(5, "Child", 2));
		document.Insert(MakeRecord(2, "Parent", 0, 100.0f, -100.0f));
		EntityRecord all = MakeRecord(9, "All");
		all.Enabled = false;
		all.Tags = { "One", "Two" };
		ComponentRecord foreign{ "SomebodyElses", 12, {} };
		SetField(foreign.Fields, "Bool", Value::MakeBool(true));
		SetField(foreign.Fields, "Int", Value::MakeInt(std::numeric_limits<std::int64_t>::min()));
		SetField(foreign.Fields, "Float", Value::MakeFloat(0.1));
		SetField(foreign.Fields, "Tiny", Value::MakeFloat(5e-324));
		SetField(foreign.Fields, "Endless", Value::MakeFloat(std::numeric_limits<double>::infinity()));
		SetField(foreign.Fields, "Vec2", Value::MakeVec2(0.1f, -0.0f));
		SetField(foreign.Fields, "Vec4", Value::MakeVec4(1, 2, 3, 4));
		SetField(foreign.Fields, "Color", Value::MakeColor(0.1f, 0.2f, 0.3f, 0.4f));
		SetField(foreign.Fields, "String", Value::MakeString(std::string("a\0\"\n", 4)));
		SetField(foreign.Fields, "Enum", Value::MakeEnum("Red"));
		SetField(foreign.Fields, "Entity", Value::MakeEntity(0xffffffffffffffffull));
		SetField(foreign.Fields, "Asset", Value::MakeAsset("x.png"));
		SetField(foreign.Fields, "None", Value());
		SetField(foreign.Fields, "List", Value::MakeList({ Value::MakeInt(1), Value::MakeString("2"), Value::MakeList({}) }));
		SetField(foreign.Fields, "Object", Value::MakeObject({ { "A", Value::MakeInt(1) }, { "B", Value::MakeObject({}) } }));
		SetField(foreign.Fields, "Future", Value::MakeOpaque(77, std::string("\x01\x00\xff", 3)));
		all.Components.push_back(std::move(foreign));
		document.Insert(std::move(all));
		document.Unknown.push_back({ { 'N', 'A', 'V', '1' }, 3, std::string("\x00\x01\x02", 3) });
		document.SetNextId(500);
		return document;
	}

} // namespace

SWIM_TEST("Reflection", "ReadsWritesAndClampsFields")
{
	TypeRegistry types;
	RegisterSample(types);
	const TypeDesc* type = types.Find("Sample");
	SWIM_REQUIRE(type != nullptr);
	Sample sample;
	ValueObject fields = type->Read(&sample);
	SWIM_CHECK(fields.size() == 10);
	SWIM_CHECK(FindField(fields, "Feeling")->AsString() == "Cross");
	SWIM_CHECK(FindField(fields, "Tint")->GetKind() == ValueKind::Color);
	SWIM_CHECK(FindField(fields, "Target")->AsEntity() == 7);
	SWIM_CHECK(FindField(fields, "Numbers")->GetList().size() == 3);
	SWIM_CHECK(type->GetDefaults() == fields);

	SetField(fields, "Count", Value::MakeInt(99));
	SetField(fields, "Feeling", Value::MakeEnum("Calm"));
	SetField(fields, "Place", Value::MakeString("nonsense"));
	SetField(fields, "Size", Value::MakeInt(2)); // Another number kind converts.
	SetField(fields, "Unheard", Value::MakeInt(1));
	type->Write(&sample, fields);
	SWIM_CHECK(sample.Count == 10);
	SWIM_CHECK(sample.Feeling == Mood::Calm);
	SWIM_CHECK(sample.Place == glm::vec3(1.0f, 2.0f, 3.0f));
	SWIM_CHECK(sample.Size == 2.0f);
	SetField(fields, "Feeling", Value::MakeEnum("Unknown"));
	type->Write(&sample, fields);
	SWIM_CHECK(sample.Feeling == Mood::Calm);
	SWIM_CHECK(MakeLabel("BaseColor") == "Base Color");
}

SWIM_TEST("Reflection", "EngineTypesTakeTheirOwnDefaults")
{
	TypeRegistry types;
	RegisterEngineTypes(types);

	for (const auto& type : types.GetTypes())
	{
		if (type->Make)
		{
			const auto object = type->Make();
			type->Write(object.get(), type->GetDefaults());
			SWIM_CHECK(type->Read(object.get()) == type->GetDefaults());
		}
	}
}

SWIM_TEST("Reflection", "ModulesTakeTheirTypesAlong")
{
	TypeRegistry types;
	RegisterEngineTypes(types);
	const std::size_t count = types.GetTypes().size();
	const auto revision = types.GetRevision();
	types.SetModule("Game");
	RegisterSample(types);
	SWIM_CHECK(types.Find("Sample") != nullptr);
	types.RemoveModule("Game");
	SWIM_CHECK(types.Find("Sample") == nullptr);
	SWIM_CHECK(types.GetTypes().size() == count);
	SWIM_CHECK(types.GetRevision() != revision);
}

SWIM_TEST("Reflection", "EulerAnglesComeBack")
{
	for (const glm::vec3 degrees : { glm::vec3(10, 20, 30), glm::vec3(-60, 170, -100), glm::vec3(0, -45, 0) })
	{
		const glm::vec3 back = QuatToEuler(EulerToQuat(degrees));
		SWIM_CHECK(glm::length(back - degrees) < 0.01f);
	}

	const glm::quat straightUp = EulerToQuat({ 90, 30, 0 });
	SWIM_CHECK(std::abs(glm::dot(straightUp, EulerToQuat(QuatToEuler(straightUp)))) > 0.9999f);
}

SWIM_TEST("SceneFile", "BinaryAndTextRoundTripsKeepEverything")
{
	const SceneDocument document = MakeDocument();
	std::string error;
	const auto bytes = WriteSceneFile(document);
	const auto read = ReadSceneFile(bytes, &error);
	SWIM_REQUIRE(read.has_value());
	SWIM_CHECK(*read == document);
	SWIM_CHECK(WriteSceneFile(*read) == bytes); // The same scene is the same file.

	const std::string text = DumpSceneText(document);
	const auto parsed = ParseSceneText(text, &error);
	SWIM_REQUIRE(parsed.has_value());
	SWIM_CHECK(*parsed == document);
	SWIM_CHECK(DumpSceneText(*parsed) == text);
}

SWIM_TEST("SceneFile", "DamageIsRefusedEverywhere")
{
	const auto bytes = WriteSceneFile(MakeDocument());

	// Every byte flipped and every length cut: an error, never a crash or a changed scene.
	for (std::size_t i = 0; i < bytes.size(); ++i)
	{
		auto damaged = bytes;
		damaged[i] ^= std::byte{ 0x40 };
		std::string error;
		SWIM_CHECK(!ReadSceneFile(damaged, &error).has_value());
		SWIM_CHECK(!error.empty());
		SWIM_CHECK(!ReadSceneFile(std::span(bytes).first(i)).has_value());
	}

	auto newer = bytes;
	newer[8] = std::byte{ 2 };
	std::string error;
	SWIM_CHECK(!ReadSceneFile(newer, &error));
	SWIM_CHECK(error.find("newer") != std::string::npos);
	SWIM_CHECK(!ParseSceneText("{\"Format\":\"other\"}", &error));
	SWIM_CHECK(!ParseSceneText("{", &error));
}

SWIM_TEST("SceneFile", "SavesAtomically")
{
	const Swim::Tests::TemporaryFolder temporary;
	const auto& folder = temporary.Get();
	const auto file = folder / "A.swimscene";
	std::string error;
	SceneDocument document = MakeDocument();
	SWIM_REQUIRE(SaveSceneFile(file, document, &error));
	document.Name = "Second";
	SWIM_REQUIRE(SaveSceneFile(file, document, &error));
	SWIM_CHECK(LoadSceneFile(file)->Name == "Second");
	std::size_t files = 0;

	for (const auto& entry : std::filesystem::directory_iterator(folder))
	{
		(void)entry;
		++files;
	}

	SWIM_CHECK(files == 1); // No temporary files left.

	// A save that cannot finish says so and leaves nothing behind (here a folder is in the way).
	std::filesystem::create_directories(folder / "B.swimscene" / "x");
	error.clear();
	SWIM_CHECK(!SaveSceneFile(folder / "B.swimscene", document, &error));
	SWIM_CHECK(std::distance(std::filesystem::directory_iterator(folder), {}) == 2);
	SWIM_CHECK(!error.empty());
	SWIM_CHECK(!LoadSceneFile(folder / "missing.swimscene", &error));
}

SWIM_TEST("SceneFile", "OldVersionsAreUpgradedAndUnknownTypesKept")
{
	TypeRegistry types;
	RegisterEngineTypes(types);
	RegisterSample(types, 2);
	SceneDocument document = MakeDocument();
	EntityRecord old = MakeRecord(20, "Old");
	old.Components.push_back({ "Sample", 1, { { "Amount", Value::MakeInt(8) } } });
	document.Insert(old);
	const EntityRecord before = *document.Find(9);
	SWIM_CHECK(UpgradeDocument(types, document) == 1);
	const ComponentRecord* sample = document.Find(20)->Find("Sample");
	SWIM_CHECK(sample->Version == 2);
	SWIM_CHECK(FindField(sample->Fields, "Count")->AsInt() == 8);
	SWIM_CHECK(FindField(sample->Fields, "Amount") == nullptr);
	SWIM_CHECK(*document.Find(9) == before);
}

SWIM_TEST("SceneFile", "ParentLoopsAreCut")
{
	SceneDocument document;
	document.Insert(MakeRecord(1, "A", 3));
	document.Insert(MakeRecord(2, "B", 1));
	document.Insert(MakeRecord(3, "C", 2));
	document.Insert(MakeRecord(4, "D", 99));
	const auto bytes = WriteSceneFile(document); // Written whole even so.
	SWIM_CHECK(ReadSceneFile(bytes)->GetCount() == 4);
	SWIM_CHECK(document.RepairParents() == 2);
	SWIM_CHECK(document.GetChildren(0).size() == 2);
	SWIM_CHECK(document.GetSubtree(document.GetChildren(0).front()).size() == 3);
	SWIM_CHECK(document.RepairParents() == 0);
}

SWIM_TEST("SceneSpawner", "MakesAndFollowsRecords")
{
	Swim::Tests::HeadlessEngine engine(
		[](SceneSystem& scenes)
		{
			scenes.RegisterSceneType<Scene>("Empty");
		},
		"Empty");
	SWIM_REQUIRE(engine.Started());
	engine.Tick(2);
	TypeRegistry types;
	RegisterEngineTypes(types);
	RegisterSample(types);
	types.Behavior<Watcher>("Watcher").Field("Speed", &Watcher::Speed).Field("Target", &Watcher::Target);
	Scene& scene = engine.Scene();
	SceneDocument document;
	EntityRecord child = MakeRecord(1, "Child", 2, 1.0f);
	child.Components.push_back({ "Watcher", 1, { { "Speed", Value::MakeFloat(4.0) }, { "Target", Value::MakeEntity(3) } } });
	document.Insert(child);
	document.Insert(MakeRecord(2, "Parent", 0, 10.0f));
	EntityRecord last = MakeRecord(3, "Last");
	last.Components.push_back({ "Sample", 1, { { "Count", Value::MakeInt(5) } } });
	last.Components.push_back({ "Rigidbody", 1, {} });
	last.Components.push_back({ "NoSuchType", 1, {} });
	document.Insert(last);
	EntityRecord off = MakeRecord(4, "Off");
	off.Enabled = false;
	document.Insert(off);
	document.Insert(MakeRecord(5, "UnderOff", 4));

	SceneSpawner spawner(scene, types, nullptr, true);
	spawner.SpawnAll(document);
	const auto one = spawner.Find(1);
	SWIM_REQUIRE(scene.IsValid(one));
	SWIM_CHECK(scene.GetParent(one) == spawner.Find(2));
	SWIM_CHECK(!scene.IsValid(spawner.Find(4)));
	SWIM_CHECK(!scene.IsValid(spawner.Find(5)));
	SWIM_CHECK(scene.GetRegistry().get<Sample>(spawner.Find(3)).Count == 5);
	SWIM_CHECK(scene.GetRegistry().all_of<Rigidbody>(spawner.Find(3)));
	engine.Tick(3);
	const auto* watcher = scene.GetBehavior<Watcher>(one);
	SWIM_REQUIRE(watcher != nullptr);
	SWIM_CHECK(watcher->Speed == 4.0f);
	SWIM_CHECK(watcher->FoundTarget);
	SWIM_CHECK(watcher->Steps > 0);
	SWIM_CHECK(FindField(*spawner.ReadLive(1, "Watcher"), "Speed")->AsNumber() == 4.0);

	// Changes of records.
	document.Find(1)->Parent = 0;
	document.Find(1)->Name = "Renamed";
	document.Find(1)->Remove("Watcher");
	SetField(document.Find(1)->Find("Transform")->Fields, "Position", Value::MakeVec3(7, 8, 9));
	spawner.Sync(document, 1);
	SWIM_CHECK(scene.GetParent(one) == entt::null);
	SWIM_CHECK(scene.GetEntityName(one) == "Renamed");
	SWIM_CHECK(scene.GetBehavior<Watcher>(one) == nullptr);
	SWIM_CHECK(scene.GetRegistry().get<Transform>(one).GetPosition() == glm::vec3(7, 8, 9));
	document.Find(4)->Enabled = true;
	spawner.Sync(document, 4);
	SWIM_CHECK(scene.IsValid(spawner.Find(5)));
	document.Remove(3);
	spawner.Sync(document, 3);
	SWIM_CHECK(!scene.IsValid(spawner.Find(3)));

	// What the game makes for itself never takes an id a file could have.
	SWIM_CHECK(scene.GetSerializedEntityId(scene.CreateEntity("Runtime")).Value > (1ull << 48));
}

SWIM_TEST("SceneSpawner", "StillScenesHaveNoBehavioursOrBodies")
{
	Swim::Tests::HeadlessEngine engine(
		[](SceneSystem& scenes)
		{
			scenes.RegisterSceneType<Scene>("Empty");
		},
		"Empty", EngineState::Stopped);
	SWIM_REQUIRE(engine.Started());
	engine.Tick(2);
	TypeRegistry types;
	RegisterEngineTypes(types);
	SceneDocument document;
	EntityRecord record = MakeRecord(1, "Spinning");
	record.Components.push_back({ "Rotator", 1, {} });
	record.Components.push_back({ "Rigidbody", 1, {} });
	record.Components.push_back({ "Light", 1, {} });
	document.Insert(record);
	SceneSpawner spawner(engine.Scene(), types, nullptr, false);
	spawner.SpawnAll(document);
	const auto entity = spawner.Find(1);
	SWIM_CHECK(engine.Scene().GetBehavior<Rotator>(entity) == nullptr);
	SWIM_CHECK(!engine.Scene().GetRegistry().all_of<Rigidbody>(entity));
	SWIM_CHECK(engine.Scene().GetRegistry().all_of<Light>(entity));
}

SWIM_TEST("SceneStreamer", "CellsComeAndGo")
{
	Swim::Tests::HeadlessEngine engine(
		[](SceneSystem& scenes)
		{
			scenes.RegisterSceneType<Scene>("Empty");
		},
		"Empty");
	SWIM_REQUIRE(engine.Started());
	engine.Tick(2);
	TypeRegistry types;
	RegisterEngineTypes(types);
	SceneDocument document;
	document.CellSize = 50.0f;
	std::uint64_t id = 1;

	for (int x = 0; x < 20; ++x)
	{
		for (int i = 0; i < 10; ++i)
		{
			const std::uint64_t root = id++;
			document.Insert(MakeRecord(root, "Root", 0, static_cast<float>(x) * 50.0f + 5.0f, 5.0f));
			document.Insert(MakeRecord(id++, "Leaf", root));
		}
	}

	EntityRecord always = MakeRecord(id++, "Always", 0, 900.0f);
	always.Tags = { "Always Loaded" };
	const std::uint64_t alwaysId = always.Id;
	document.Insert(always);
	std::string error;
	const auto file = SceneFileCells::Open(WriteSceneFile(document), &error);
	SWIM_REQUIRE(file != nullptr);
	SWIM_CHECK(file->GetCells().size() == 21);
	SceneSpawner spawner(engine.Scene(), types, nullptr, true);
	SceneStreamer streamer(file, spawner, engine->GetJobSystem(), { .LoadRadius = 60.0f, .UnloadRadius = 80.0f, .EntitiesPerUpdate = 6 });
	streamer.Update({ 0, 0, 0 });
	SWIM_CHECK(!streamer.IsIdle());
	streamer.Finish({ 0, 0, 0 });
	SWIM_CHECK(streamer.IsIdle());
	SWIM_CHECK(streamer.GetLoadedCount() == 3); // The one that is always there, 0..50 and 50..100.
	SWIM_CHECK(engine.Scene().IsValid(spawner.Find(1)));
	SWIM_CHECK(engine.Scene().IsValid(spawner.Find(alwaysId)));
	SWIM_CHECK(!engine.Scene().IsValid(spawner.Find(200)));

	// Slices: walking on makes a few entities a frame until all are there.
	int frames = 0;

	do
	{
		streamer.Update({ 500, 0, 0 });
		engine.Tick();
	} while (!streamer.IsIdle() && ++frames < 1000);

	SWIM_CHECK(frames >= 3);
	SWIM_CHECK(!engine.Scene().IsValid(spawner.Find(1)));
	SWIM_CHECK(engine.Scene().IsValid(spawner.Find(201)));
	SWIM_CHECK(engine.Scene().GetParent(spawner.Find(202)) == spawner.Find(201));
	SWIM_CHECK(streamer.GetError().empty());
}
