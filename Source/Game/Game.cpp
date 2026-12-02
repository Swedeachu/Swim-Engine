#include "Game/Game.h"

#include "Engine/Systems/Scene/SceneSystem.h"
#include "Game/Behaviors/BallShooter.h"
#include "Game/Behaviors/Motion.h"
#include "Game/Scenes/MainMenu.h"
#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalLab.h"
#include "Game/Scenes/ProfileTerrain.h"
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
		scenes.RegisterSceneType<PortalLab>("PortalLab");
		scenes.RegisterSceneType<PortalEndless>("PortalEndless");
		scenes.RegisterSceneType<ProfileTerrain>("ProfileTerrain");

		if (scenes.GetStartupScene().empty())
		{
			scenes.SetStartupScene("MainMenu");
		}
	}

} // namespace Game
