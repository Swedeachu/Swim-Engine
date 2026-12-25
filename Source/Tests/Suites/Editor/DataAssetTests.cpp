#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/AssetRefs.h"
#include "Editor/Core/GameExport.h"
#include "Editor/Core/ToolValues.h"
#include "Engine/IO/Pack.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/Project/DataAssets.h"
#include "Engine/Systems/Project/ProjectCheck.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include <chrono>
#include <thread>

using namespace Engine;
using Swim::Tooling::Json;

namespace
{

	enum class Finish
	{
		Gloss,
		Matte,
	};

	struct Paint
	{
		std::string Name;
		glm::vec3 Color{ 1.0f };
		Finish Coat = Finish::Gloss;
	};

	struct Gear
	{
		std::string Name = "Gear";
		float Ratio = 1.0f;
	};

	struct Engines
	{
		float Power = 100.0f;
		std::vector<Gear> Gears;
	};

	struct Car
	{
		std::string Name;
		float Speed = 1.0f;
		int Doors = 4;
		Engines Motor;
		std::vector<Gear> Spares;
		DataRef<Paint> Coat;
		std::vector<DataRef<Paint>> Others;
		AssetPath Model;
	};

	struct Garage
	{
		DataRef<Car> Shown;
	};

	void RegisterCars(TypeRegistry& types, bool later = false)
	{
		types.Data<Paint>("Paint", { .Category = "Race/Garage", .Tint = 0xff8800 })
			.Field("Name", &Paint::Name)
			.Field("Color", &Paint::Color, { .Flags = FieldFlags::Color })
			.Field("Coat", &Paint::Coat, { .Choices = { "Gloss", "Matte" } });
		types.Struct<Gear>("Gear").Field("Name", &Gear::Name).Field(later ? "Reduction" : "Ratio", &Gear::Ratio, { .FormerNames = { "Ratio" } });
		types.Struct<Engines>("Engine Data").Field("Power", &Engines::Power).Field("Gears", &Engines::Gears);
		auto car = types.Data<Car>("Car", { .Version = later ? 2u : 1u,
											  .Upgrade =
												  [](std::uint32_t from, ValueObject& fields)
											  {
												  if (const Value* speed = FindField(fields, "Speed"); speed && from < 2)
												  {
													  SetField(fields, "Speed", Value::MakeFloat(speed->AsNumber() * 2.0));
												  }
											  } });
		car.Field(later ? "Title" : "Name", &Car::Name, { .FormerNames = { "Name" } })
			.Field("Speed", &Car::Speed, { .Min = 0.0 })
			.Field("Motor", &Car::Motor)
			.Field("Spares", &Car::Spares)
			.Field("Coat", &Car::Coat)
			.Field("Others", &Car::Others)
			.Field("Model", &Car::Model, { .Extensions = ".glb" });

		if (!later)
		{
			car.Field("Doors", &Car::Doors);
		}

		types.Component<Garage>("Garage").Field("Shown", &Garage::Shown);
	}

	Car MakeCar()
	{
		Car car;
		car.Name = "T\xC3\xA4st";
		car.Speed = 0.1f;
		car.Doors = 2;
		car.Motor.Power = 312.7f;
		car.Motor.Gears = { { "First", 3.1f }, { "Second", 1.7f } };
		car.Spares = { { "Old", 9.0f } };
		car.Coat.Path = "Paints/Red.swimdata";
		car.Others = { { "Paints/Red.swimdata" }, {} };
		return car;
	}

	bool Same(const Car& a, const Car& b)
	{
		const auto gears = [](const std::vector<Gear>& x, const std::vector<Gear>& y)
		{
			return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const Gear& i, const Gear& j) { return i.Name == j.Name && i.Ratio == j.Ratio; });
		};
		return a.Name == b.Name && a.Speed == b.Speed && a.Doors == b.Doors && a.Motor.Power == b.Motor.Power && gears(a.Motor.Gears, b.Motor.Gears) &&
			gears(a.Spares, b.Spares) && a.Coat == b.Coat && a.Others == b.Others && a.Model.Path == b.Model.Path;
	}

	ValueObject FieldsOf(const TypeRegistry& types, const char* name, const void* object)
	{
		ValueObject fields = types.Find(name)->Read(object);
		SetField(fields, DataTypeField, Value::MakeString(name));
		return fields;
	}

	struct Fixture
	{
		Swim::Tests::TemporaryFolder Folder;
		TypeRegistry Types;
		Project Game;

		Fixture()
		{
			RegisterEngineTypes(Types);
			Types.SetModule("Racing");
			RegisterCars(Types);
			Types.SetModule("");
			Game = *Project::Create(Folder.Get() / "Game", "My Game");
			Paint red;
			red.Name = "Red";
			red.Color = { 0.7f, 0.1f, 0.05f };
			red.Coat = Finish::Matte;
			const Car car = MakeCar();
			Write("Paints/Red.swimdata", FieldsOf(Types, "Paint", &red));
			Write("Cars/2_b.swimdata", FieldsOf(Types, "Car", &car));
			Write("Cars/10_c.swimdata", FieldsOf(Types, "Car", &car));
			Write("Cars/1_paint.swimdata", FieldsOf(Types, "Paint", &red));
		}

		void Write(const std::string& path, const ValueObject& fields) { WriteText(path, DumpFields(fields)); }

		void WriteText(const std::string& path, const std::string& text)
		{
			const auto file = Game.GetAssetsFolder() / path;
			std::filesystem::create_directories(file.parent_path());
			Swim::Platform::WriteFileAtomic(file, text);
		}
	};

	template <typename Test> bool Wait(Test test)
	{
		for (int i = 0; i < 500 && !test(); ++i)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}

		return test();
	}

} // namespace

SWIM_TEST("DataAssets", "ComeBackAsTheyWere")
{
	Fixture test;
	const Car car = MakeCar();
	const ValueObject fields = FieldsOf(test.Types, "Car", &car);

	for (const bool cooked : { false, true })
	{
		std::string error;
		const std::string text = DumpFields(fields);
		const auto bytes = cooked ? WriteFields(fields) : std::vector<std::byte>(std::as_bytes(std::span(text)).begin(), std::as_bytes(std::span(text)).end());
		const auto read = ReadFields(bytes, &error);
		SWIM_REQUIRE(read.has_value());
		SWIM_CHECK(DumpFields(*read) == text);
		Car back;
		SWIM_CHECK(ApplyFields("a", *test.Types.Find("Car"), *read, &back, error));
		SWIM_CHECK(error.empty());
		SWIM_CHECK(Same(car, back));
	}

	auto damaged = WriteFields(fields);
	damaged[damaged.size() / 2] ^= std::byte{ 1 };
	std::string error;
	SWIM_CHECK(!ReadFields(damaged, &error).has_value());
	SWIM_CHECK(!error.empty());
	damaged.resize(10);
	SWIM_CHECK(!ReadFields(damaged, &error).has_value());
}

SWIM_TEST("DataAssets", "SurviveOtherFields")
{
	Fixture test;
	TypeRegistry later;
	RegisterEngineTypes(later);
	RegisterCars(later, true);
	const Car car = MakeCar();
	Car back;
	std::string problem;
	SWIM_CHECK(ApplyFields("Cars/A.swimdata", *later.Find("Car"), FieldsOf(test.Types, "Car", &car), &back, problem));
	SWIM_CHECK(problem.empty()); // A field that is gone is no problem.
	SWIM_CHECK(back.Name == car.Name); // It is called Title now.
	SWIM_CHECK(back.Speed == 0.2f);	   // The upgrade of version 2.
	SWIM_CHECK(back.Doors == 4);
	SWIM_REQUIRE(back.Motor.Gears.size() == 2);
	SWIM_CHECK(back.Motor.Gears[1].Ratio == 1.7f); // Renamed inside a part, in a list.

	// Brought up to date once, not again.
	ValueObject fields = FieldsOf(test.Types, "Car", &car);
	SWIM_CHECK(UpgradeData(*later.Find("Car"), fields));
	const std::string once = DumpFields(fields);
	SWIM_CHECK(!UpgradeData(*later.Find("Car"), fields));
	SWIM_CHECK(DumpFields(fields) == once);
	SWIM_CHECK(FindField(fields, "Doors") != nullptr); // Kept, in case it comes back.

	// What does not fit is named with its file and field, and the rest is read.
	ValueObject wrong = FieldsOf(test.Types, "Car", &car);
	SetField(wrong, "Speed", Value::MakeString("fast"));
	SetField(wrong, "Doors", Value::MakeFloat(3.0)); // As good as a whole number.
	back = {};
	SWIM_CHECK(ApplyFields("Cars/A.swimdata", *test.Types.Find("Car"), wrong, &back, problem));
	SWIM_CHECK(problem.find("Cars/A.swimdata") != std::string::npos && problem.find("Car.Speed") != std::string::npos);
	SWIM_CHECK(problem.find("Doors") == std::string::npos);
	SWIM_CHECK(back.Name == car.Name && back.Doors == 3 && back.Speed == 1.0f);
	SWIM_CHECK(!ApplyFields("Cars/A.swimdata", *test.Types.Find("Paint"), wrong, &back, problem));
	SWIM_CHECK(problem == "Cars/A.swimdata: it is a Car, not a Paint");

	// Components have fields with former names too.
	ComponentRecord component{ "Garage", 1, { { "Shown", Value::MakeAsset("Cars/2_b.swimdata") } } };
	SWIM_CHECK(!UpgradeComponent(test.Types, component));
}

SWIM_TEST("DataAssets", "AreLoadedOnceAndFollowTheirFiles")
{
	Fixture test;
	Swim::Jobs::JobSystem jobs;
	SWIM_REQUIRE(jobs.Initialize());
	DataAssets data(test.Types);
	data.SetFiles(ProjectFiles::FromFolder(test.Game.GetFolder()), &jobs);
	SWIM_CHECK(!data.Load<Car>("") && data.Load<Car>("").IsReady());

	auto car = data.Load<Car>("Cars/2_b.swimdata");
	SWIM_REQUIRE(Wait([&] { return car.IsReady(); }));
	SWIM_REQUIRE(car.Get() != nullptr);
	SWIM_CHECK(Same(*car.Get(), MakeCar()));
	SWIM_CHECK(data.LoadNow<Car>("Cars/2_b.swimdata") == car);
	const auto paint = data.LoadNow(car.Get()->Coat);
	SWIM_REQUIRE(paint.Get() != nullptr);
	SWIM_CHECK(paint.Get()->Name == "Red" && paint.Get()->Coat == Finish::Matte);
	SWIM_CHECK(data.LoadNow<Car>("Cars/None.swimdata").Get() == nullptr);
	SWIM_CHECK(data.LoadNow<Car>("Cars/None.swimdata").GetError().find("Cars/None.swimdata") != std::string::npos);
	SWIM_CHECK(data.LoadNow<Paint>("Cars/2_b.swimdata").Get() == nullptr); // Of another type.

	// By number, and only those of the type.
	const auto all = data.LoadFolder<Car>("Cars");
	SWIM_REQUIRE(all.size() == 2);
	SWIM_CHECK(all[0].GetPath() == "Cars/2_b.swimdata" && all[1].GetPath() == "Cars/10_c.swimdata");
	SWIM_CHECK(data.GetRevision() == 0);

	// Another file: the handle has the new one, and who held the old one still does.
	const auto old = car.Get();
	Car next = MakeCar();
	next.Speed = 77.0f;
	next.Name = "A longer name";
	test.Write("Cars/2_b.swimdata", FieldsOf(test.Types, "Car", &next));
	SWIM_CHECK(Wait([&] { data.Update(); return car.Get()->Speed == 77.0f; }));
	SWIM_CHECK(old->Speed == 0.1f);
	SWIM_CHECK(data.GetRevision() == 1);

	// One that cannot be read leaves the last good one, and says so.
	test.WriteText("Cars/2_b.swimdata", "{ nonsense");
	SWIM_CHECK(Wait([&] { data.Update(); return !car.GetError().empty(); }));
	SWIM_CHECK(car.Get()->Speed == 77.0f);

	// While it is edited the file does not matter.
	next.Speed = 5.0f;
	data.SetFields("Cars/2_b.swimdata", FieldsOf(test.Types, "Car", &next));
	SWIM_CHECK(car.Get()->Speed == 5.0f && car.GetError().empty());
	test.Write("Cars/2_b.swimdata", FieldsOf(test.Types, "Car", old.get()));
	data.DropFields();
	SWIM_CHECK(car.Get()->Speed == 0.1f);
}

SWIM_TEST("DataAssets", "OutliveTheirCode")
{
	Fixture test;
	Swim::Jobs::JobSystem jobs;
	SWIM_REQUIRE(jobs.Initialize());
	DataAssets data(test.Types);
	data.SetFiles(ProjectFiles::FromFolder(test.Game.GetFolder()), &jobs);
	const auto before = data.LoadNow<Car>("Cars/2_b.swimdata");
	const auto loading = data.Load<Car>("Cars/10_c.swimdata");
	const std::string file = *Swim::Platform::ReadWholeTextFile(test.Game.GetAssetsFolder() / "Cars" / "2_b.swimdata");

	data.Clear();
	test.Types.RemoveModule("Racing");
	SWIM_CHECK(before.Get()->Speed == 0.1f);
	const auto gone = data.LoadNow<Car>("Cars/2_b.swimdata");
	SWIM_CHECK(gone.Get() == nullptr && !gone.GetError().empty());
	const auto fields = ProjectFiles::FromFolder(test.Game.GetFolder())->ReadFields("Assets/Cars/2_b.swimdata");
	SWIM_REQUIRE(fields.has_value());
	SWIM_CHECK(test.Types.FindAsset("Cars/2_b.swimdata", *fields) == nullptr);
	SWIM_CHECK(DumpFields(*fields) == file); // Nothing is lost of a type nobody knows.

	data.Clear();
	test.Types.SetModule("Racing");
	RegisterCars(test.Types);
	test.Types.SetModule("");
	const auto again = data.LoadNow<Car>("Cars/2_b.swimdata");
	SWIM_REQUIRE(again.Get() != nullptr);
	SWIM_CHECK(Same(*again.Get(), MakeCar()));
}

SWIM_TEST("DataAssets", "StructsComeFirst")
{
	TypeRegistry types;
	std::string error;

	try
	{
		types.Data<Car>("Car").Field("Motor", &Car::Motor);
	}
	catch (const std::invalid_argument& problem)
	{
		error = problem.what();
	}

	SWIM_CHECK(error.find("Car.Motor") != std::string::npos);
}

SWIM_TEST("DataAssets", "AreCheckedMovedAndExported")
{
	Fixture test;
	SceneDocument scene;
	EntityRecord entity;
	entity.Id = scene.NewId();
	entity.Name = "Garage";
	entity.Components = { { "Transform", 1, {} }, { "Camera", 1, {} }, { "Garage", 1, { { "Shown", Value::MakeAsset("Cars/2_b.swimdata") } } } };
	scene.Insert(entity);
	test.Game.StartupScene = "Scenes/Main.swimscene";
	test.Game.StartupFilm.clear();
	test.Game.Save();
	std::filesystem::create_directories(test.Game.GetScenesFolder());
	SWIM_REQUIRE(SaveSceneFile(test.Game.GetScenesFolder() / "Main.swimscene", scene));
	SWIM_CHECK(FindProjectProblems(test.Game.GetFolder(), test.Types).empty());

	// Moved: the scene, and the data assets that name it.
	SwimEditor::AssetMove moved;
	std::string error;
	SWIM_REQUIRE(SwimEditor::MoveAsset(test.Game, "Assets/Paints", "Assets/Colours", moved, &error));
	SWIM_CHECK(moved.Files.size() == 2 && moved.Problems.empty());
	SWIM_REQUIRE(SwimEditor::MoveAsset(test.Game, "Assets/Cars/2_b.swimdata", "Assets/Cars/2_x.swimdata", moved, &error));
	SWIM_CHECK(FindProjectProblems(test.Game.GetFolder(), test.Types).empty());
	SWIM_CHECK(SwimEditor::FindAssetUses(test.Game, "Assets/Colours/Red.swimdata").size() == 4); // Coat and Others of two cars.
	const auto uses = SwimEditor::FindAssetUses(test.Game, "Assets/Cars/2_x.swimdata");
	SWIM_REQUIRE(uses.size() == 1);
	SWIM_CHECK(uses[0].File == "Scenes/Main.swimscene" && uses[0].Where == "Garage, Garage.Shown");

	// Exported: all of them, in the form for games.
	SwimEditor::ExportSettings settings;
	settings.Project = test.Game;
	settings.Folder = test.Folder.Get() / "Out";
	settings.Player = test.Folder.Get() / "Player.exe";
	settings.Shaders = test.Folder.Get() / "Shaders";
	settings.Fonts = test.Folder.Get() / "Fonts";
	std::filesystem::create_directories(settings.Shaders);
	std::filesystem::create_directories(settings.Fonts);
	Swim::Platform::WriteFileAtomic(settings.Player, "program");
	Swim::Platform::WriteFileAtomic(settings.Shaders / "A.spv", "shader");
	Swim::Platform::WriteFileAtomic(settings.Fonts / "Font.ttf", "font");

	for (const auto& type : test.Types.GetTypes())
	{
		settings.Types[type->Name] = type->Kind == TypeCategory::Behavior;
	}

	SwimEditor::GameExport exporter;
	exporter.Start(settings);
	std::optional<SwimEditor::ExportResult> result;
	SWIM_REQUIRE(Wait([&] { result = result ? result : exporter.TakeResult(); return result.has_value(); }));
	SWIM_REQUIRE(result->Ok);
	const auto pack = Swim::IO::PackReader::FromFile(settings.Folder / "Game.swpk", &error);
	SWIM_REQUIRE(pack != nullptr);
	DataAssets data(test.Types);
	data.SetFiles(ProjectFiles::FromPack(pack));
	const auto cars = data.LoadFolder<Car>("Cars");
	SWIM_REQUIRE(cars.size() == 2);
	Car expected = MakeCar();
	expected.Coat.Path = "Colours/Red.swimdata";
	expected.Others[0].Path = "Colours/Red.swimdata";
	SWIM_CHECK(Same(*cars[0].Get(), expected));
	SWIM_CHECK(data.LoadNow(cars[0].Get()->Coat).Get()->Name == "Red");

	// A reference to one of another type, and a field nobody has.
	Car wrong = MakeCar();
	wrong.Coat.Path = "Cars/10_c.swimdata";
	wrong.Others.clear();
	ValueObject fields = FieldsOf(test.Types, "Car", &wrong);
	SetField(fields, "Wings", Value::MakeInt(2));
	test.Write("Cars/2_x.swimdata", fields);
	test.WriteText("Cars/Other.swimdata", "{ \"$Type\": \"Boat\" }");
	SWIM_CHECK(FindProjectProblems(test.Game.GetFolder(), test.Types).size() == 3);
}

SWIM_TEST("DataAssets", "AgentsWriteTheirParts")
{
	Fixture test;
	const TypeDesc& type = *test.Types.Find("Car");
	ValueObject fields = MakeData(type);
	SwimEditor::ApplyPlainJson(type, fields, Json::Parse(R"({ "Motor": { "Power": 5, "Gears": [ { "Name": "One" } ] }, "Speed": 3 })"), {});
	SwimEditor::ApplyPlainJson(type, fields, Json::Parse(R"({ "Motor": { "Power": 6 } })"), {});
	Car car;
	std::string problem;
	SWIM_REQUIRE(ApplyFields("a", type, fields, &car, problem));
	SWIM_CHECK(car.Motor.Power == 6.0f && car.Speed == 3.0f);
	SWIM_REQUIRE(car.Motor.Gears.size() == 1);
	SWIM_CHECK(car.Motor.Gears[0].Name == "One" && car.Motor.Gears[0].Ratio == 1.0f);
	SWIM_CHECK(!SwimEditor::ToPlainJson(fields).Contains("$Type"));
	SWIM_CHECK(test.Types.GetTarget(*type.FindField("Coat")) == test.Types.Find("Paint"));
	SWIM_CHECK(test.Types.GetTarget(*type.FindField("Others")) == test.Types.Find("Paint"));
	SWIM_CHECK(test.Types.GetTarget(*type.FindField("Model")) == nullptr);
}
