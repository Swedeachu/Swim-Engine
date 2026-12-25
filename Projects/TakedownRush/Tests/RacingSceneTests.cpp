#include "Tests/Framework/Test.h"

#include "Engine/Components/Light.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Racing/CarDamage.h"
#include "Racing/CarFiles.h"
#include "Racing/CourseData.h"
#include "Racing/CourseFile.h"
#include "Racing/CourseProps.h"
#include "Racing/CourseScene.h"
#include "Racing/GarageScene.h"
#include "Racing/RaceCar.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceTypes.h"
#include "Racing/Track.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace TakedownRush;

// Takedown Rush's courses, cars and paints are files of its project.

// The menu's scene has a car and a view of its own, and they are where the game had them.
SWIM_TEST("TakedownRushScenes", "TheGarageHasItsCar")
{
	const auto scene = GetGarageScene();
	SWIM_REQUIRE(scene != nullptr);
	SWIM_REQUIRE(IsGarage(*scene));
	const GarageStage stage = ReadGarage(*scene);
	SWIM_CHECK(glm::length(glm::normalize(stage.Target - stage.Eye) - glm::normalize(stage.CarAt - stage.Eye)) < 0.35f);
	SWIM_CHECK(stage.CarAt.y > 0.0f);
	SWIM_CHECK(std::count_if(scene->GetEntities().begin(), scene->GetEntities().end(), [](const Engine::EntityRecord& record) { return record.Find("Garage Car") != nullptr; }) == 1);
}

SWIM_TEST("TakedownRushScenes", "EveryCourseIsAScene")
{
	SWIM_REQUIRE(GetRaceFiles() != nullptr);

	for (int i = 0; i < TrackCount; ++i)
	{
		const auto scene = GetCourseScene(i);
		SWIM_REQUIRE(scene != nullptr);
		SWIM_CHECK(HasCourse(*scene));

		// Written and read again, in both forms of the file, it is the same course.
		std::string error;
		const auto again = Engine::ReadSceneFile(Engine::WriteSceneFile(WriteCourse(GetCourse(i))), &error);
		SWIM_REQUIRE(again.has_value());
		const auto course = ReadCourse(*again, error);
		SWIM_REQUIRE(course != nullptr);
		SWIM_CHECK(IsSameCourse(*course, GetCourse(i), false));
	}
}

// Heights are kept as steps between the lowest and the highest.
SWIM_TEST("TakedownRushScenes", "ACourseFileKeepsItsHeights")
{
	CourseData data;
	data.Land.Width = 3;
	data.Land.Height = 2;
	data.Land.Values = { -14.0f, 3.25f, 87.5f, 0.0f, 12.0f, 41.0f };
	data.RoofSize = 2;
	data.Roofs = { -1e9f, 6.0f, 22.5f, -1e9f };
	const CourseData again = ReadCourseData(WriteCourseData(data));
	SWIM_REQUIRE(again.Land.Values.size() == data.Land.Values.size());
	SWIM_REQUIRE(again.Roofs.size() == data.Roofs.size());

	for (std::size_t k = 0; k < data.Land.Values.size(); ++k)
	{
		SWIM_CHECK(std::abs(again.Land.Values[k] - data.Land.Values[k]) < 0.01f);
	}

	for (std::size_t k = 0; k < data.Roofs.size(); ++k)
	{
		SWIM_CHECK(data.Roofs[k] < -1e8f ? again.Roofs[k] < -1e8f : std::abs(again.Roofs[k] - data.Roofs[k]) < 0.01f);
	}
}

// A place's scene is one for all the ways round it: none of them may be the poorer for that.
SWIM_TEST("TakedownRushScenes", "EveryWayRoundIsLitAndDressed")
{
	Engine::TypeRegistry types;
	Engine::RegisterEngineTypes(types);
	constexpr std::size_t Stretch = 50; // Samples: 100 m.

	for (int place = 0; place < TrackCount; ++place)
	{
		const auto scene = GetCourseScene(place);
		SWIM_REQUIRE(scene != nullptr);
		std::vector<glm::vec3> things;

		for (const Engine::EntityRecord& record : scene->GetEntities())
		{
			if (record.Find("Model"))
			{
				things.emplace_back(Engine::GetWorldMatrix(*scene, record)[3]);
			}
		}

		float first = 0.0f; // Things beside each metre of the first way round.

		for (int route = 0; route < GetRouteCount(place); ++route)
		{
			Track track;
			track.Generate(GetCourse(place + route * TrackCount));
			const std::string name = std::string(track.GetTheme().Name) + ", route " + std::to_string(route + 1);
			const std::vector<TrackSample>& road = track.Main().Samples;
			const auto near = [&road](const glm::vec3& p, float reach, std::size_t from, std::size_t to)
			{
				return std::any_of(road.begin() + static_cast<std::ptrdiff_t>(from), road.begin() + static_cast<std::ptrdiff_t>(to),
					[&](const TrackSample& s) { return glm::distance(p, s.Position) < reach; });
			};
			const auto beside = std::count_if(things.begin(), things.end(), [&](const glm::vec3& p) { return near(p, 45.0f, 0, road.size()); });
			const float dressed = static_cast<float>(beside) / track.GetLength();
			first = route == 0 ? dressed : first;
			SWIM_CHECK_MESSAGE(dressed > first * 0.6f, name + ": " + std::to_string(dressed) + " things a metre, the first has " + std::to_string(first));

			const auto bytes = GetRaceFiles()->Read("Assets/" + GetCourseDataPath(track.GetDesign(), route));
			SWIM_REQUIRE(bytes.has_value());
			std::vector<CourseData::Lamp> lit = ReadCourseData(*bytes).Lamps;
			const auto most = static_cast<std::size_t>(MostLamps(track.GetTheme().Night));
			const auto dark = CourseProps::GetDarkLamps(*scene, track, most - std::min(most, lit.size()));

			for (const Engine::EntityRecord& record : scene->GetEntities())
			{
				Engine::Light light;

				if (Engine::ReadComponent(types, record, "Light", &light) && light.Kind == Engine::LightKind::Point && !dark.contains(record.Id))
				{
					lit.push_back({ glm::vec3(Engine::GetWorldMatrix(*scene, record)[3]), glm::vec3(1.0f), light.Intensity, light.Range });
				}
			}

			SWIM_CHECK(lit.size() <= most);

			for (std::size_t from = 0; track.GetTheme().Night && from + Stretch <= road.size(); from += Stretch)
			{
				const bool light = std::any_of(lit.begin(), lit.end(), [&](const CourseData::Lamp& lamp) { return near(lamp.Position, lamp.Range, from, from + Stretch); });
				SWIM_CHECK_MESSAGE(light, name + ": no lamp from " + std::to_string(from * 2) + " m on");
			}
		}
	}
}

SWIM_TEST("TakedownRushScenes", "AnEditedCourseIsTheOneDriven")
{
	std::string error;
	auto edited = ReadCourse(*GetCourseScene(0), error);
	SWIM_REQUIRE(edited != nullptr);
	SWIM_CHECK(IsSameCourse(*edited, GetCourse(0), false));
	edited->Theme.Exposure += 0.5f;
	SWIM_CHECK(!IsSameCourse(*edited, GetCourse(0), false));
	SWIM_CHECK(IsSameCourse(*edited, GetCourse(0), true)); // Only the picture.
	edited->Corners[2].At.x += 20.0f;
	edited->Corners[2].Width = 26.0f;
	edited->Corners[2].Bank = 6.0f;
	SWIM_CHECK(!IsSameCourse(*edited, GetCourse(0), true));
	FinishCourse(*edited);

	Track before;
	before.Generate(GetCourse(0));
	Track after;
	after.Generate(*edited);
	SWIM_CHECK(before.GetLength() != after.GetLength());

	const auto version = GetCoursesVersion();
	const float x = edited->Corners[2].At.x;
	SWIM_CHECK(SetCourse(0, std::move(edited)).empty());
	SWIM_CHECK(GetCoursesVersion() != version);
	SWIM_CHECK(GetCourse(0).Corners[2].At.x == x);
	SWIM_CHECK(GetCourse(TrackCount).Corners[2].At.x == x); // Its other route as well.

	SWIM_CHECK(ReloadCourses().empty());
	SWIM_CHECK(GetCourse(0).Corners[2].At.x != x);
}

SWIM_TEST("TakedownRushScenes", "CarsAreFiles")
{
	const auto files = GetRaceFiles();
	SWIM_REQUIRE(files != nullptr);
	SWIM_CHECK(GetRaceData().LoadFolder<CarAsset>("Cars").size() == static_cast<std::size_t>(CarTypeCount));
	SWIM_CHECK(GetRaceData().LoadFolder<PaintAsset>("Paints").size() == static_cast<std::size_t>(PaintCount + WonPaintCount));

	const float speed = GetCarType(0).Stats.Speed;
	const auto car = GetRaceData().LoadFolder<CarAsset>("Cars").front();

	// Each comes in the paint of its number and drives by the shared numbers.
	for (int i = 0; i < CarTypeCount; ++i)
	{
		SWIM_CHECK(GetCarPaint(i) == i);
		SWIM_CHECK(GetCarHandling(i).TopSpeed == CarHandling{}.TopSpeed);
	}

	// Edited, as the editor hands it on.
	auto fields = files->ReadFields("Assets/" + car.GetPath());
	SWIM_REQUIRE(fields.has_value());
	Engine::SetField(*fields, "Speed", Engine::Value::MakeFloat(speed * 0.5));
	SWIM_CHECK(!FollowCars());

	// Two that drive already: one as it comes, one with stats of its own.
	std::vector<RaceCar> driving(2);
	driving[0].Setup.CarType = driving[1].Setup.CarType = 0;
	driving[0].Setup.Style = driving[1].Setup.Style = GetCarType(0).Style;
	driving[0].Setup.Stats = GetCarType(0).Stats;
	driving[1].Setup.Stats = { 9.0f, 1.0f, 1.0f, 1.0f, 1.0f };
	driving[0].Retune(driving[0].Setup.Stats);
	driving[1].Retune(driving[1].Setup.Stats);
	driving[0].Tuning.Mass = 1234.0f;
	const float fast = driving[0].Tuning.TopSpeed;
	const float own = driving[1].Tuning.TopSpeed;
	GetRaceData().SetFields(car.GetPath(), *fields);
	FollowCarData(driving);
	SWIM_CHECK(driving[0].Tuning.TopSpeed < fast && driving[0].Setup.Stats.Speed == GetCarType(0).Stats.Speed);
	SWIM_CHECK(driving[0].Tuning.Mass == 1234.0f); // Its body stays.
	SWIM_CHECK(driving[1].Tuning.TopSpeed == own);
	SWIM_CHECK_NEAR(GetCarType(0).Stats.Speed, speed * 0.5f, 1e-4f);
	GetRaceData().DropFields();
	SWIM_CHECK(ReloadCars().empty());
	SWIM_CHECK(GetCarType(0).Stats.Speed == speed);
}

// A person who opens a model file sees one thing, not a heap of all that moves or breaks.
SWIM_TEST("TakedownRushScenes", "KitsHoldOneModelInAFile")
{
	const std::filesystem::path models = GetRaceFiles()->GetFolder() / "Assets" / "Models";
	std::size_t seen = 0;

	for (const auto& entry : std::filesystem::recursive_directory_iterator(models))
	{
		const std::string path = entry.path().lexically_relative(models).generic_string();
		const auto depth = std::count(path.begin(), path.end(), '/');
		const bool kit = path.starts_with("Props/") || path.starts_with("Flame/") || path.starts_with("Reel/") || path.find("/Moving/") != std::string::npos || (path.find("/SetPieces/") != std::string::npos && depth == 3);

		if (!kit || entry.path().extension() != ".glb")
		{
			continue;
		}

		std::ifstream file(entry.path(), std::ios::binary);
		std::string text(200000, '\0');
		file.read(text.data(), static_cast<std::streamsize>(text.size()));
		const std::size_t scene = text.find("\"scenes\":");
		SWIM_REQUIRE(scene != std::string::npos);
		const std::string nodes = text.substr(scene, text.find(']', scene) - scene);
		SWIM_CHECK_MESSAGE(nodes.find(',', nodes.find("\"nodes\":")) == std::string::npos, path + " holds several models: " + nodes);
		++seen;
	}

	SWIM_CHECK(seen > 100);
}

SWIM_TEST("TakedownRushScenes", "WhatMovesHasAModel")
{
	for (int i = 0; i < TrackCount; ++i)
	{
		for (int route = 0; route < GetRouteCount(i); ++route)
		{
			const auto bytes = GetRaceFiles()->Read("Assets/" + GetCourseDataPath(GetCourse(i + route * TrackCount), route));
			SWIM_REQUIRE(bytes.has_value());

			for (const CourseData::Mover& mover : ReadCourseData(*bytes).Movers)
			{
				const std::string path = "Assets/" + mover.File + "/" + mover.Node + ".glb";
				SWIM_CHECK_MESSAGE(std::filesystem::exists(GetRaceFiles()->GetFolder() / path), path);
			}
		}
	}
}

// Glass lies 8 mm above the paint. A dent takes both along, or the paint shows through the window.
SWIM_TEST("TakedownRushScenes", "DentsKeepTheGlassAboveThePaint")
{
	for (std::uint32_t seed = 1; seed <= 20; ++seed)
	{
		DentedBody body;
		body.Lo = glm::vec3(-1.0f, -1.0f, -4.0f);
		body.Hi = glm::vec3(1.0f, 1.0f, 0.0f);
		const auto sheet = [&](float half, int cells, float z)
		{
			const auto first = static_cast<std::uint32_t>(body.Mesh.Vertices.size());
			const auto across = static_cast<std::uint32_t>(cells + 1);

			for (int i = 0; i < (cells + 1) * (cells + 1); ++i)
			{
				Swim::Render::StandardVertex vertex{};
				vertex.Position = { half * (2.0f * static_cast<float>(i % (cells + 1)) / static_cast<float>(cells) - 1.0f), half * (2.0f * static_cast<float>(i / (cells + 1)) / static_cast<float>(cells) - 1.0f), z };
				body.Mesh.Vertices.push_back(vertex);
			}

			for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(cells * cells); ++i)
			{
				const std::uint32_t at = first + i / static_cast<std::uint32_t>(cells) * across + i % static_cast<std::uint32_t>(cells);
				body.Mesh.Indices.insert(body.Mesh.Indices.end(), { at, at + 1, at + across + 1, at, at + across + 1, at + across });
			}
		};
		sheet(1.0f, 26, 0.0f);
		const std::size_t paint = body.Mesh.Indices.size();
		const std::size_t glass = body.Mesh.Vertices.size();
		sheet(0.7f, 11, 0.008f);
		std::vector<GlassBit> bits;
		body.Hit({ 0.2f, -0.1f, 0.0f }, { 0.0f, 0.0f, -0.2f }, false, seed, bits);
		SWIM_REQUIRE(body.Changed);
		float least = 1.0f;

		for (std::size_t v = glass; v < body.Mesh.Vertices.size(); ++v)
		{
			const auto& p = body.Mesh.Vertices[v].Position;

			for (std::size_t i = 0; i < paint; i += 3)
			{
				const auto& a = body.Mesh.Vertices[body.Mesh.Indices[i]].Position;
				const auto& b = body.Mesh.Vertices[body.Mesh.Indices[i + 1]].Position;
				const auto& c = body.Mesh.Vertices[body.Mesh.Indices[i + 2]].Position;
				const float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
				const float u = ((p[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (p[1] - a[1])) / area;
				const float w = ((b[0] - a[0]) * (p[1] - a[1]) - (p[0] - a[0]) * (b[1] - a[1])) / area;

				if (u >= 0.0f && w >= 0.0f && u + w <= 1.0f)
				{
					least = std::min(least, p[2] - (a[2] + (b[2] - a[2]) * u + (c[2] - a[2]) * w));
				}
			}
		}

		SWIM_CHECK_MESSAGE(least > 0.0f, "paint " + std::to_string(-least) + " m above the glass, seed " + std::to_string(seed));
	}
}
