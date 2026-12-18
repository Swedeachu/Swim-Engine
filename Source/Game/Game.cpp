#include "Game/Game.h"

#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Game/Behaviors/BallShooter.h"
#include "Game/Behaviors/Motion.h"
#include "Game/ManCat/ManCatScenes.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Scenes/MainMenu.h"
#include "Game/Scenes/PathTracingLab.h"
#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalLab.h"
#include "Game/Scenes/ProfileTerrain.h"
#include "Game/Scenes/RacingLoading.h"
#include "Game/Scenes/RacingMenu.h"
#include "Game/Scenes/RacingPodium.h"
#include "Game/Scenes/RacingRace.h"
#include "Game/Scenes/Sandbox.h"
#include "Game/Scenes/WaterPlayground.h"

namespace Game
{

	void Register(Engine::SceneSystem& scenes)
	{
		// Behaviours constructible by name (commands, data-driven spawning).
		scenes.RegisterBehaviorType<Spin>("Spin");
		scenes.RegisterBehaviorType<BallShooter>("BallShooter");
		scenes.RegisterBehaviorType<Projectile>("Projectile");

		scenes.RegisterSceneType<MainMenu>("MainMenu");
		scenes.RegisterSceneType<Sandbox>("Sandbox");
		scenes.RegisterSceneType<WaterPlayground>("WaterPlayground");
		scenes.RegisterSceneType<PathTracingLab>("PathTracingLab");
		scenes.RegisterSceneType<PortalLab>("PortalLab");
		scenes.RegisterSceneType<PortalEndless>("PortalEndless");
		scenes.RegisterSceneType<ProfileTerrain>("ProfileTerrain");
		scenes.RegisterSceneType<RacingMenu>("RacingMenu");
		scenes.RegisterSceneType<RacingLoading>("RacingLoading");
		scenes.RegisterSceneType<RacingRace>("RacingRace");
		scenes.RegisterSceneType<RacingPodium>("RacingPodium");
		scenes.RegisterSceneType<ManCat::ManCatLoading>("ManCatLoading");
		scenes.RegisterSceneType<ManCat::ManCatMenu>("ManCatMenu");
		scenes.RegisterSceneType<ManCat::ManCatGame>("ManCat");

		// Takedown Rush has its own loading screen; the engine's only fades to black.
		// So does Man Cat.
		for (const char* name : { "RacingMenu", "RacingLoading", "RacingRace", "RacingPodium", "ManCatLoading", "ManCatMenu", "ManCat" })
		{
			Engine::LoadingScreen::AddPlainScene(name);
		}

		if (scenes.GetStartupScene().empty())
		{
			scenes.SetStartupScene("MainMenu");
		}
	}

	void RegisterCommands(Swim::Commands::CommandRegistry& commands)
	{
		Racing::RegisterRaceCommands(commands);
		ManCat::RegisterCommands(commands);
	}

} // namespace Game
