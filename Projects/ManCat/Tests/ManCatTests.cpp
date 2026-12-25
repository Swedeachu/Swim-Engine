#include "Cast/ManCatMoves.h"
#include "City/CityScene.h"
#include "City/ManCatCity.h"
#include "City/TitleScene.h"
#include "Play/ManCatGame.h"
#include "Scenes/ManCatScenes.h"

#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Project/ProjectCheck.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Tests/Framework/Test.h"
#include "Tests/Suites/Engine/HeadlessEngine.h"
#include "Tools/AssetCompiler/GltfImporter.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

extern "C" void SwimGameRegister(Engine::TypeRegistry& types);

namespace
{

	const Engine::TypeRegistry& Types()
	{
		static const auto types = []
		{
			auto made = std::make_unique<Engine::TypeRegistry>();
			Engine::RegisterEngineTypes(*made);
			SwimGameRegister(*made);
			return made;
		}();
		return *types;
	}

	Engine::SceneDocument ReadScene(const std::string& path)
	{
		std::string error;
		auto read = Engine::ProjectFiles::FromFolder(SWIM_PROJECT_FOLDER)->ReadScene(path, &error);

		if (!read)
		{
			std::cerr << error << '\n';
		}

		SWIM_REQUIRE(read.has_value());
		return std::move(*read);
	}

	Engine::SceneDocument ReadCity() { return ReadScene("Scenes/PortFeline.swimscene"); }

	using Triangle = std::array<glm::vec3, 3>;

	// What is seen of a scene: the triangles of its models, where the engine puts them. The middle of
	// the bottom of a file's bounds stands at its entity.
	std::vector<Triangle> ReadSeen(const Engine::SceneDocument& scene)
	{
		std::vector<Triangle> seen;

		for (const Engine::EntityRecord& record : scene.GetEntities())
		{
			const Engine::ComponentRecord* model = record.Find("Model");
			const Engine::Value* file = model ? Engine::FindField(model->Fields, "File") : nullptr;

			if (!file)
			{
				continue;
			}

			const auto read = Swim::AssetCompiler::GltfImporter().Import(std::filesystem::path(SWIM_PROJECT_FOLDER) / "Assets" / file->AsString());
			SWIM_REQUIRE(static_cast<bool>(read));
			std::vector<Triangle> own;
			glm::vec3 low(std::numeric_limits<float>::max());
			glm::vec3 high(-low);

			for (const auto& node : read.Model.Nodes)
			{
				if (!node.MeshIndex)
				{
					continue;
				}

				const auto& [at, turn, size] = node.LocalTransform;
				const glm::mat4 where = glm::translate(glm::mat4(1.0f), { at[0], at[1], at[2] }) * glm::mat4_cast(glm::quat(turn[3], turn[0], turn[1], turn[2])) *
					glm::scale(glm::mat4(1.0f), { size[0], size[1], size[2] });

				for (const auto& primitive : read.Model.Meshes.at(*node.MeshIndex).Primitives)
				{
					for (std::size_t i = 0; i + 2 < primitive.Indices.size(); i += 3)
					{
						Triangle& triangle = own.emplace_back();

						for (std::size_t corner = 0; corner < 3; ++corner)
						{
							const auto& from = primitive.Vertices.at(primitive.Indices[i + corner]).Position;
							triangle[corner] = glm::vec3(where * glm::vec4(from[0], from[1], from[2], 1.0f));
							low = glm::min(low, triangle[corner]);
							high = glm::max(high, triangle[corner]);
						}
					}
				}
			}

			const glm::vec3 foot((low.x + high.x) * 0.5f, low.y, (low.z + high.z) * 0.5f);
			const glm::mat4 place = Engine::GetWorldMatrix(scene, record) * glm::translate(glm::mat4(1.0f), -foot);

			for (Triangle& triangle : own)
			{
				for (glm::vec3& corner : triangle)
				{
					corner = glm::vec3(place * glm::vec4(corner, 1.0f));
				}

				seen.push_back(triangle);
			}
		}

		return seen;
	}

	// The highest thing seen there that is not above `from`.
	float SeenGroundAt(const std::vector<Triangle>& seen, float x, float z, float from)
	{
		float best = -1000.0f;

		for (const auto& [a, b, c] : seen)
		{
			const float area = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);

			if (std::abs(area) < 1e-6f)
			{
				continue; // A wall.
			}

			const float v = ((x - a.x) * (c.z - a.z) - (c.x - a.x) * (z - a.z)) / area;
			const float w = ((b.x - a.x) * (z - a.z) - (x - a.x) * (b.z - a.z)) / area;

			if (const float y = a.y + v * (b.y - a.y) + w * (c.y - a.y); v >= -1e-4f && w >= -1e-4f && v + w <= 1.0001f && y <= from)
			{
				best = std::max(best, y);
			}
		}

		return best;
	}

} // namespace

// The scenes load, and everything in them is known to the code beside them.
SWIM_TEST("ManCat", "TheProjectFitsTogether")
{
	for (const std::string& problem : Engine::FindProjectProblems(SWIM_PROJECT_FOLDER, Types()))
	{
		std::cerr << problem << '\n';
		SWIM_CHECK(false);
	}
}

SWIM_TEST("ManCat", "TheCityHasItsFights")
{
	const ManCat::Level level = ManCat::ReadLevel(Types(), ReadCity());
	SWIM_REQUIRE(level.Arenas.size() == 5);
	SWIM_CHECK(level.Arenas[0].Name == "Clocktower Square");
	SWIM_CHECK_EQUAL(level.Arenas[0].Chairs.size(), std::size_t{ 8 });
	SWIM_CHECK_EQUAL(level.Arenas[4].Chairs.size(), std::size_t{ 3 });
	const auto city = ManCat::MakeLevelCity(level);

	// Every fight and every chair stands on the ground the city has there.
	for (const ManCat::Arena& arena : city->Arenas)
	{
		SWIM_CHECK_NEAR(ManCat::GroundAt(*city, arena.Centre.x, arena.Centre.z + 5.0f, arena.Centre.y + 1.0f), arena.Centre.y, 0.3f);

		for (const glm::vec3& chair : arena.Chairs)
		{
			SWIM_CHECK_NEAR(ManCat::GroundAt(*city, chair.x, chair.z, chair.y + 0.2f), chair.y, 0.3f);
		}
	}
}

// What the scene leaves out is what the code would do on its own, and a changed one is obeyed.
SWIM_TEST("ManCat", "TheSceneDecides")
{
	Engine::SceneDocument scene = ReadCity();
	const ManCat::Level usual = ManCat::ReadLevel(Types(), scene);
	SWIM_CHECK(usual.Moves == ManCat::HeroMoves{});
	SWIM_CHECK(usual.Rules == ManCat::FightRules{});
	SWIM_CHECK_NEAR(usual.Storm.WindFrom, ManCat::StormSettings{}.WindFrom, 0.0001f);
	SWIM_CHECK(!usual.Start);

	const auto add = [&scene](const char* name, const char* kind, const glm::vec3& at, const glm::vec3& size)
	{
		Engine::EntityRecord record;
		record.Id = scene.NewId();
		record.Name = name;
		Engine::ComponentRecord place{ "Transform" };
		Engine::SetField(place.Fields, "Position", Engine::Value::MakeVec3(at.x, at.y, at.z));
		Engine::SetField(place.Fields, "Scale", Engine::Value::MakeVec3(size.x, size.y, size.z));
		record.Components = { place };

		if (kind)
		{
			Engine::ComponentRecord means{ "City Place" };
			Engine::SetField(means.Fields, "Kind", Engine::Value::MakeEnum(kind));
			record.Components.push_back(means);
		}
		else
		{
			Engine::ComponentRecord solid{ "Rigidbody" };
			Engine::SetField(solid.Fields, "Type", Engine::Value::MakeEnum("Static"));
			Engine::SetField(solid.Fields, "HalfExtents", Engine::Value::MakeVec3(0.5f, 0.5f, 0.5f));
			record.Components.push_back(solid);
		}

		scene.Insert(std::move(record));
	};
	add("Crate", nullptr, { 0.0f, 2.18f, 20.0f }, { 4.0f, 4.0f, 4.0f });
	add("Start", "Start", { 0.0f, 0.18f, 26.0f }, glm::vec3(1.0f));
	const auto before = ManCat::MakeLevelCity(usual);
	const auto after = ManCat::MakeLevelCity(ManCat::ReadLevel(Types(), scene));
	SWIM_CHECK_EQUAL(after->Solids.size(), before->Solids.size() + 1);
	SWIM_CHECK_NEAR(ManCat::GroundAt(*after, 0.0f, 20.0f, 50.0f), 4.18f, 0.001f);
	SWIM_CHECK_NEAR(after->Start.Position.z, 26.0f, 0.001f);
	SWIM_CHECK(before->Start.Position.y > 20.0f);
	SWIM_CHECK(ManCat::MakeLevelCity(usual)->Solids.size() == before->Solids.size());
}

// What the city is made of stands in its scene, and the files of it are there.
SWIM_TEST("ManCat", "TheCityStandsInItsScene")
{
	const Engine::SceneDocument scene = ReadCity();
	std::size_t models = 0;

	for (const Engine::EntityRecord& record : scene.GetEntities())
	{
		const Engine::ComponentRecord* model = record.Find("Model");

		if (const Engine::Value* file = model ? Engine::FindField(model->Fields, "File") : nullptr)
		{
			++models;
			SWIM_CHECK(std::filesystem::exists(std::filesystem::path(SWIM_PROJECT_FOLDER) / "Assets" / file->AsString()));
		}
	}

	const ManCat::Level level = ManCat::ReadLevel(Types(), scene);
	SWIM_CHECK(models > 40);
	SWIM_CHECK(level.Solids.size() > 1000);
	SWIM_CHECK(level.Perches.size() > 10);
}

// What he stands on is seen where it is: no floor over the streets, none under them.
SWIM_TEST("ManCat", "TheGroundIsSeenWhereItIs")
{
	const Engine::SceneDocument scene = ReadCity();
	const auto city = ManCat::MakeLevelCity(ManCat::ReadLevel(Types(), scene));
	const std::vector<Triangle> seen = ReadSeen(scene);
	std::size_t streets = 0;

	const auto check = [&](const char* what, const glm::vec3& at)
	{
		const float stands = ManCat::GroundAt(*city, at.x, at.z, at.y + 0.5f);
		const float shows = SeenGroundAt(seen, at.x, at.z, at.y + 1.0f);

		if (std::abs(stands - shows) > 0.2f)
		{
			std::cerr << what << " at " << at.x << ", " << at.z << ": solid at " << stands << ", seen at " << shows << '\n';
			SWIM_CHECK(false);
		}
	};

	for (const ManCat::Arena& arena : city->Arenas)
	{
		check(arena.Name.c_str(), arena.Centre + glm::vec3(0.0f, 0.0f, 5.0f));

		for (const glm::vec3& chair : arena.Chairs)
		{
			check("chair", chair);
		}
	}

	for (float x = -170.0f; x <= 170.0f; x += 17.0f)
	{
		for (float z = -170.0f; z <= 100.0f; z += 17.0f)
		{
			if (const float ground = ManCat::GroundAt(*city, x, z, 1000.0f); ground > -1.0f && ground < 0.5f)
			{
				++streets;
				check("street", { x, ground, z });
			}
		}
	}

	SWIM_CHECK(streets > 40);
}

// The title's moments happen where its scene has them.
SWIM_TEST("ManCat", "TheTitleHasItsPlaces")
{
	const auto places = ManCat::ReadTitlePlaces(Types(), ReadScene("Scenes/Title.swimscene"));
	const auto city = ManCat::MakeLevelCity(ManCat::ReadLevel(Types(), ReadCity()));

	for (const auto& place : places)
	{
		SWIM_REQUIRE(place.has_value());
	}

	for (const ManCat::TitlePlace on : { ManCat::TitlePlace::Roof, ManCat::TitlePlace::Street })
	{
		const glm::vec3 at = places[static_cast<std::size_t>(on)]->Position;
		SWIM_CHECK_NEAR(ManCat::GroundAt(*city, at.x, at.z, at.y + 0.3f), at.y, 0.6f);
	}
}

// The autopilot fights in the first arena for half a minute; nothing falls out of the world.
SWIM_TEST("ManCat", "EveryMovementHasItsFile")
{
	const auto files = Engine::ProjectFiles::FromFolder(SWIM_PROJECT_FOLDER);
	const auto& names = ManCat::GetChannelNames();
	std::set<std::string> left;

	for (const std::string& path : files->List("Assets/Animations", ".swimanim"))
	{
		left.insert(path);
	}

	const auto check = [&](std::string_view name, bool played)
	{
		const std::string path = "Assets/Animations/" + std::string(name) + ".swimanim";
		SWIM_CHECK_EQUAL(left.erase(path), std::size_t{ 1 });
		std::string error;
		const auto bytes = files->Read(path);
		const auto clip = bytes ? Swim::Animation::ReadChannelClip(*bytes, &error) : std::nullopt;

		if (!clip)
		{
			std::cerr << path << ": " << error << '\n';
			SWIM_CHECK(false);
			return;
		}

		SWIM_CHECK(!clip->Channels.empty());
		SWIM_CHECK(!played || (clip->Loop == 0.0f && clip->GetEnd() > 0.05f));

		for (const auto& channel : clip->Channels)
		{
			SWIM_CHECK(std::find(names.begin(), names.end(), channel.Name) != names.end());
			SWIM_CHECK(clip->Loop == 0.0f || channel.Keys.back().At <= 1.0f);
		}

		for (const auto& event : clip->Events)
		{
			SWIM_CHECK(event.Name == "Impact" && event.At > 0.0f && event.At <= clip->GetEnd());
		}
	};

	for (std::size_t i = 0; i < static_cast<std::size_t>(ManCat::ClipId::Count); ++i)
	{
		check(ManCat::GetFileName(static_cast<ManCat::ClipId>(i)), true);
	}

	for (std::size_t i = 0; i < static_cast<std::size_t>(ManCat::Motion::Count); ++i)
	{
		check(ManCat::GetFileName(static_cast<ManCat::Motion>(i)), false);
	}

	// Nor is there one that nobody plays.
	for (const std::string& path : left)
	{
		std::cerr << path << " is not used\n";
	}

	SWIM_CHECK(left.empty());
}

SWIM_TEST("ManCat", "MirroredTwiceItIsTheSame")
{
	const auto rig = ManCat::DescribeChannels();
	SWIM_CHECK_EQUAL(rig.Channels.size(), ManCat::ShapeChannels);

	for (const auto& channel : rig.Channels)
	{
		const auto* twin = channel.Mirror.empty() ? &channel : rig.Find(channel.Mirror);
		SWIM_REQUIRE(twin != nullptr);
		SWIM_CHECK(twin->Mirror == (channel.Mirror.empty() ? "" : channel.Name) && twin->Flips == channel.Flips);
	}
}

SWIM_TEST("ManCat", "TheAutopilotPlays")
{
	ManCat::GetSession().Autopilot = true;
	ManCat::GetSession().StartArena = 0;
	Swim::Tests::HeadlessEngine engine(
		[](Engine::SceneSystem& scenes)
		{
			scenes.SetProject(Engine::ProjectFiles::FromFolder(SWIM_PROJECT_FOLDER), &Types());
			scenes.RegisterSceneType<ManCat::ManCatGame>("ManCat");
		},
		"ManCat");

	SWIM_REQUIRE(engine.Started());
	SWIM_REQUIRE(engine.Tick(1800));
	SWIM_CHECK_EQUAL(ManCat::GetLevel().Arenas.size(), std::size_t{ 5 });
	SWIM_CHECK(ManCat::GetLevelScene() != nullptr);
	ManCat::GetSession().Autopilot = false;
	ManCat::GetSession().StartArena = -1;
}
