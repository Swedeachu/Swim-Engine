#include "Engine/Systems/Project/GameModule.h"

#include "Behaviors/BallShooter.h"
#include "Behaviors/BlackHole.h"
#include "Behaviors/LightSwarm.h"
#include "Behaviors/Motion.h"
#include "Behaviors/ReflectionLabFloor.h"
#include "Behaviors/SoundZone.h"
#include "Behaviors/TentacleAnimator.h"
#include "Director.h"
#include "Scenes/ProfileTerrain.h"

// What the project's scenes can use of its code.
SWIM_GAME(Sandbox)
{
	using namespace Sandbox;
	types.SceneClass<ProfileTerrain>("ProfileTerrain");
	types.Commands(
		[](Swim::Commands::CommandRegistry& commands)
		{
			Director::RegisterCommands(commands);
		});
	types.Behavior<Director>("Director", { .Category = "Sandbox", .Tooltip = "The panel, the renderer's features and the sandbox.* commands." })
		.Field("Sun", &Director::Sun, { .Tooltip = "The directional Light that the panel turns." })
		.Field("Camera", &Director::Camera)
		.Field("Shooter", &Director::Shooter)
		.Field("BlackHole", &Director::Hole)
		.Field("LabFloor", &Director::LabFloor)
		.Field("LightSwarm", &Director::Swarm)
		.Field("Views", &Director::Views, { .Tooltip = "Each entity below it is a view: number keys, the panel, sandbox.view." })
		.Field("InfoPanel", &Director::InfoPanel, { .Tooltip = "Where the panel in the world stands." })
		.Field("DropPoint", &Director::DropPoint, { .Tooltip = "Balls and shapes come down here.", .Step = 0.05 })
		.Field("CloudCoverage", &Director::CloudCoverage, { .Tooltip = "0 is a clear sky.", .Min = 0.0, .Max = 1.0, .Flags = Engine::FieldFlags::Slider })
		.Field("Boxes", &Director::Boxes, { .Tooltip = "The field of boxes that the GPU makes, culls and draws by itself." });
	types.Behavior<Orbit>("Orbit", { .Category = "Sandbox", .Tooltip = "Moves the entity on a circle around where it stands." })
		.Field("Radius", &Orbit::Radius, { .Min = 0.0, .Step = 0.05 })
		.Field("Speed", &Orbit::Speed, { .Tooltip = "Radians per second; below 0 the other way round.", .Step = 0.01 })
		.Field("Rise", &Orbit::Rise, { .Tooltip = "Metres up and down, twice a round.", .Step = 0.01 })
		.Field("Phase", &Orbit::Phase, { .Tooltip = "Radians.", .Step = 0.01 });
	types.Behavior<BallShooter>("Ball Shooter", { .Category = "Sandbox", .Tooltip = "F throws balls from the camera." })
		.Field("Speed", &BallShooter::Speed, { .Tooltip = "Metres per second.", .Min = 0.0, .Step = 0.1 })
		.Field("Interval", &BallShooter::Interval, { .Tooltip = "Seconds from one to the next.", .Min = 0.01, .Step = 0.005 })
		.Field("Life", &BallShooter::Life, { .Tooltip = "Seconds until a ball is gone.", .Min = 0.1, .Step = 0.1 });
	types.Behavior<TentacleAnimator>("Tentacle", { .Category = "Sandbox", .Tooltip = "A swaying column, skinned on the GPU." })
		.Field("Height", &TentacleAnimator::Height, { .Min = 0.1, .Max = 20.0, .Step = 0.02 })
		.Field("Phase", &TentacleAnimator::Phase, { .Step = 0.02 })
		.Field("Color", &TentacleAnimator::Color, { .Min = 0.0, .Flags = Engine::FieldFlags::Color });
	types.Behavior<SoundZone>("Sound Zone", { .Category = "Sandbox", .Tooltip = "Sounds while something is in the entity's trigger." })
		.Field("Sound", &SoundZone::Sound)
		.Field("Tag", &SoundZone::Tag, { .Tooltip = "Only what has this tag counts." });
	types.Behavior<ReflectionLabFloor>("Reflection Floor", { .Category = "Sandbox", .Tooltip = "A floor whose look the panel changes." })
		.Field("Start", &ReflectionLabFloor::Start, { .Choices = { "Checker", "Green", "Rainbow", "Removed" } });
	types.Behavior<BlackHole>("Black Hole", { .Category = "Sandbox", .Tooltip = "Bends the light around it. Its scale is twice the radius." })
		.Field("Radius", &BlackHole::Radius, { .Tooltip = "Schwarzschild's, in metres.", .Min = 0.05, .Max = 10.0, .Step = 0.01 });
	types.Behavior<MouseDrag>("Mouse Drag", { .Category = "Sandbox", .Tooltip = "The left mouse button takes hold of the entity." });

	using Swarm = LightSwarm;
	types.Behavior<Swarm>("Light Swarm", { .Category = "Sandbox", .Tooltip = "Coloured lights that roam a box." })
		.Field("Count", &Swarm::Count, { .Min = 0.0, .Max = 2000.0 })
		.Field(
			"BoxMin",
			[](Swarm& swarm) -> glm::vec3&
			{
				return swarm.Swarm.BoxMin;
			},
			{ .Tooltip = "In the world.", .Step = 0.05 })
		.Field(
			"BoxMax",
			[](Swarm& swarm) -> glm::vec3&
			{
				return swarm.Swarm.BoxMax;
			},
			{ .Step = 0.05 })
		.Field(
			"MinSpeed",
			[](Swarm& swarm) -> float&
			{
				return swarm.Swarm.MinSpeed;
			},
			{ .Tooltip = "Metres per second.", .Min = 0.0, .Step = 0.02 })
		.Field(
			"MaxSpeed",
			[](Swarm& swarm) -> float&
			{
				return swarm.Swarm.MaxSpeed;
			},
			{ .Min = 0.0, .Step = 0.02 })
		.Field(
			"Steering",
			[](Swarm& swarm) -> float&
			{
				return swarm.Swarm.Steering;
			},
			{ .Tooltip = "How sharply they turn.", .Min = 0.01, .Step = 0.02 })
		.Field(
			"Seed",
			[](Swarm& swarm) -> std::uint32_t&
			{
				return swarm.Swarm.Seed;
			},
			{  });
}
