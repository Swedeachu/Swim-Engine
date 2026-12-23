#include "Game/Game.h"

#include "Game/GameGraphics.h"

#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Game/Behaviors/BallShooter.h"
#include "Game/Behaviors/Motion.h"
#include "Game/ManCat/ManCatScenes.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/ManCat/ManCatLoadingCard.h"
#include "Game/Racing/RaceLoadingCard.h"
#include "Game/Racing/RacingWork.h"
#include "Game/Scenes/MainMenu.h"
#include "Game/Scenes/PathTracingLab.h"
#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalLab.h"
#include "Game/Scenes/ProfileTerrain.h"
#include "Game/Scenes/RacingMenu.h"
#include "Game/Scenes/RacingPodium.h"
#include "Game/Scenes/RacingRace.h"
#include "Game/Scenes/RacingTour.h"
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
		scenes.RegisterSceneType<RacingRace>("RacingRace");
		scenes.RegisterSceneType<RacingPodium>("RacingPodium");
		scenes.RegisterSceneType<RacingTour>("RacingTour");
		scenes.RegisterSceneType<ManCat::ManCatLoading>("ManCatLoading");
		scenes.RegisterSceneType<ManCat::ManCatMenu>("ManCatMenu");
		scenes.RegisterSceneType<ManCat::ManCatGame>("ManCat");

		// Both games show a loading screen of their own instead of the engine's.
		for (const char* name : { "RacingMenu", "RacingRace", "RacingPodium" })
		{
			Engine::LoadingScreen::AddCoveredScene(name, Racing::LoadingCard::Cover);
		}

		for (const char* name : { "ManCatLoading", "ManCatMenu", "ManCat" })
		{
			Engine::LoadingScreen::AddCoveredScene(name, ManCat::LoadingCard::Cover);
		}

		if (scenes.GetStartupScene().empty())
		{
			scenes.SetStartupScene("MainMenu");
		}
	}

	void RegisterCommands(Swim::Commands::CommandRegistry& commands)
	{
		Graphics::RegisterCommands(commands);
		Racing::RegisterRaceCommands(commands);
		ManCat::RegisterCommands(commands);
	}

	void Shutdown() { Racing::StopWork(); }

} // namespace Game
