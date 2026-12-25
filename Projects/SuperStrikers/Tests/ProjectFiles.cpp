#include "Art/Stadium.h"
#include "GameFiles.h"
#include "GroundScene.h"
#include "Tests/Framework/Test.h"

#include "Engine/Systems/Project/ProjectCheck.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <iostream>
#include <set>
#include <string>

extern "C" void SwimGameRegister(Engine::TypeRegistry& types);

// The tests read the clubs and grounds of the project they belong to.
namespace
{

	const bool given = []
	{
		SuperStrikers::SetGameFiles(Engine::ProjectFiles::FromFolder(SWIM_PROJECT_FOLDER));
		return true;
	}();

	using namespace SuperStrikers;

	SWIM_TEST("Strikers.Files", "EveryClubAndGroundIsThere")
	{
		SWIM_CHECK_EQUAL(ReloadClubs(), std::string());
		std::set<std::string> names;
		std::set<AbilityKind> abilities;

		for (int team = 0; team < TeamCount; ++team)
		{
			const TeamInfo& club = GetTeam(team);
			SWIM_CHECK(names.insert(club.Name).second);
			SWIM_CHECK(abilities.insert(club.Ability).second);
			SWIM_CHECK_EQUAL(std::string(club.Short).size(), std::size_t{ 3 });
			SWIM_CHECK(club.CaptainStats.Pace > 0.0f && club.KeeperStats.Reach > 0.0f);
		}

		for (int ground = 0; ground < StadiumCount; ++ground)
		{
			SWIM_CHECK(names.insert(GetStadium(ground).Name).second);
		}
	}

	SWIM_TEST("Strikers.Files", "FilesMatchTheCode")
	{
		Engine::TypeRegistry types;
		Engine::RegisterEngineTypes(types);
		SwimGameRegister(types);
		const auto problems = Engine::FindProjectProblems(SWIM_PROJECT_FOLDER, types);

		for (const auto& problem : problems)
		{
			std::cerr << problem << '\n';
		}

		SWIM_CHECK(problems.empty());
	}

	SWIM_TEST("Strikers.Files", "EveryGroundHasItsScene")
	{
		Engine::TypeRegistry types;
		Engine::RegisterEngineTypes(types);
		RegisterGroundTypes(types);
		std::set<int> grounds;

		for (const std::string& path : GetGameFiles()->List("Scenes", ".swimscene"))
		{
			std::string error;
			const auto scene = GetGameFiles()->ReadScene(path, &error);
			SWIM_REQUIRE(scene.has_value());

			for (const Engine::EntityRecord& record : scene->GetEntities())
			{
				if (const auto* found = record.Find("Street Ground"))
				{
					StreetGround ground;
					types.Find("Street Ground")->Write(&ground, found->Fields);
					SWIM_CHECK_EQUAL(static_cast<int>(ground.Ground), Engine::GetFileNumber(path));
					grounds.insert(static_cast<int>(ground.Ground));
				}
			}
		}

		SWIM_CHECK_EQUAL(grounds.size(), static_cast<std::size_t>(StadiumCount));
	}

} // namespace
