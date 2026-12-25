#include "Chambers/Arena.h"
#include "Chambers/ChamberTypes.h"
#include "Scenes/PortalEndless.h"
#include "Scenes/PortalLab.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Project/ProjectCheck.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Tests/Framework/Test.h"
#include "Tests/Suites/Engine/HeadlessEngine.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>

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

	Swim::Tests::HeadlessEngine Play(const char* scene)
	{
		return Swim::Tests::HeadlessEngine(
			[](Engine::SceneSystem& scenes)
			{
				scenes.SetProject(Engine::ProjectFiles::FromFolder(SWIM_PROJECT_FOLDER), &Types());
				scenes.RegisterSceneType<Portals::PortalLab>("PortalLab");
				scenes.RegisterSceneType<Portals::PortalEndless>("PortalEndless");
			},
			scene);
	}

	template <typename T> glm::vec3 PlaceOf(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();
		const auto view = registry.view<T, Engine::Transform>();
		return view.begin() == view.end() ? glm::vec3(-1000.0f) : registry.get<Engine::Transform>(*view.begin()).GetWorldPosition(registry);
	}

} // namespace

// The scenes load, and everything in them is known to the code beside them.
SWIM_TEST("Portals.Project", "FilesMatchTheCode")
{
	const auto problems = Engine::FindProjectProblems(SWIM_PROJECT_FOLDER, Types());

	for (const auto& problem : problems)
	{
		std::cerr << problem << '\n';
	}

	SWIM_CHECK(problems.empty());
}

SWIM_TEST("Portals.Lab", "TheSceneFileBecomesTheChamber")
{
	auto engine = Play("PortalLab");
	SWIM_REQUIRE(engine.Started());
	SWIM_REQUIRE(engine.Tick(5));
	auto& scene = engine.Scene();
	SWIM_CHECK_EQUAL(scene.GetName(), std::string("PortalLab"));
	SWIM_CHECK_EQUAL(scene.GetRegistry().view<Portals::ChamberPart>().size(), std::size_t{ 94 });
	SWIM_CHECK_EQUAL(scene.GetRegistry().view<Portals::ChamberProp>().size(), std::size_t{ 12 });

	// The platform is on its way to the other side of the gap.
	SWIM_REQUIRE(engine.Tick(270));
	const glm::vec3 platform = PlaceOf<Portals::ChamberPlatform>(scene);
	SWIM_CHECK(platform.z < -2.0f && platform.z > -2.6f);
	SWIM_CHECK_EQUAL(platform.x, -10.0f);
}

SWIM_TEST("Portals.Lab", "ThePlateHoldsTheDoorOpen")
{
	auto engine = Play("PortalLab");
	SWIM_REQUIRE(engine.Started());
	SWIM_REQUIRE(engine.Tick(5));
	SWIM_CHECK(PlaceOf<Portals::ChamberDoor>(engine.Scene()).y < 2.01f);
	SWIM_CHECK(engine.Command("lab.view 0 0 -14"));
	SWIM_REQUIRE(engine.Tick(120));
	SWIM_CHECK(PlaceOf<Portals::ChamberDoor>(engine.Scene()).y > 5.8f);
	SWIM_CHECK(engine.Command("lab.view 0 0 -10"));
	SWIM_REQUIRE(engine.Tick(180));
	SWIM_CHECK(PlaceOf<Portals::ChamberDoor>(engine.Scene()).y < 2.01f);
}

SWIM_TEST("Portals.Lab", "EnteringItAgainBuildsItAgain")
{
	auto engine = Play("PortalLab");
	SWIM_REQUIRE(engine.Started());
	SWIM_REQUIRE(engine.Tick(5));
	SWIM_CHECK(engine.Command("scene PortalLab"));
	SWIM_REQUIRE(engine.Tick(30));
	SWIM_CHECK_EQUAL(engine.Scene().GetRegistry().view<Portals::ChamberPart>().size(), std::size_t{ 94 });
	SWIM_CHECK_EQUAL(engine.Scene().GetRegistry().view<Portals::ChamberProp>().size(), std::size_t{ 12 });
}

SWIM_TEST("Portals.Endless", "SmallChambersCanBeSolvedAndRepeat")
{
	int made = 0;

	for (const std::uint32_t seed : { 3u, 41u, 977u })
	{
		const auto first = Portals::MakePocket(seed, {}, {});
		const auto again = Portals::MakePocket(seed, {}, {});
		SWIM_CHECK(first.Cells.size() == again.Cells.size() && first.Idea == again.Idea && first.Width == again.Width);

		if (!first.Cells.empty())
		{
			++made;
			SWIM_CHECK(Portals::SolveArena(first).Solvable);
		}
	}

	SWIM_CHECK(made > 0);
}

SWIM_TEST("Portals.Endless", "StartsFromItsSceneFile")
{
	Engine::SceneDocument document;
	document.Name = "Small";
	Engine::EntityRecord record;
	record.Id = document.NewId();
	record.Name = "Chambers";
	Engine::ComponentRecord settings{ "Endless Chambers" };
	Engine::SetField(settings.Fields, "Seed", Engine::Value::MakeInt(41));
	Engine::SetField(settings.Fields, "SmallFirst", Engine::Value::MakeBool(true));
	record.Components.push_back(std::move(settings));
	document.Insert(std::move(record));
	Portals::SetPlayedScene(std::make_shared<const Engine::SceneDocument>(std::move(document)));
	auto engine = Play("PortalEndless");
	const bool started = engine.Started();
	Portals::SetPlayedScene(nullptr);
	SWIM_REQUIRE(started);
	SWIM_REQUIRE(engine.Tick(5));
	SWIM_CHECK_EQUAL(engine.Scene().GetName(), std::string("PortalEndless"));
}
