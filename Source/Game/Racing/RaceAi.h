#pragma once

#include "Game/Racing/RaceCar.h"
#include "Game/Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>

// The CPU driver: follows the racing line (and takes shortcuts), brakes for corners from the
// track's speed profile, dodges traffic and wrecks, burns boost on straights, and goes for
// takedowns when a rival is alongside. The player's autopilot is the same driver.
namespace Game::Racing
{

	// Something on the road the driver has to dodge or can hit: another racer or traffic.
	struct RoadObstacle
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		glm::vec3 Forward{ 0.0f, 0.0f, -1.0f };
		float HalfWidth = 1.0f;
		float HalfLength = 2.2f;
		int Car = -1;		  // Racer index, or -1 for traffic.
		bool Wrecked = false; // A wreck lying on the road (racer or traffic).
		bool Heavy = false;	  // A bus or truck: never ram it.
	};

	struct DriverStyle
	{
		float Skill = 0.8f;		 // 0..1: how close to the limit it brakes and how clean its line is.
		float Aggression = 0.5f; // 0..1: how often it goes for takedowns.
		float ShortcutChance = 0.5f;
		bool SafeAutopilot = false; // The player's autopilot: never rams, gives traffic room.
	};

	class CpuDriver
	{

	  public:

		void Reset(const DriverStyle& style, std::uint32_t seed);

		// One fixed step of driving. `target`: a racer it should hunt (Road Rage rivals), or -1.
		DriveInput Think(const RaceCar& self, const Track& track, std::span<const RoadObstacle> obstacles, float time, float dt, int target = -1);

		const DriverStyle& GetStyle() const { return style; }

		// Debug and the camera: where it is aiming.
		glm::vec3 AimPoint() const { return aim; }

		int PlannedPath() const { return plannedPath; }

		float TargetSpeed() const { return targetSpeed; }

	  private:

		float Random();

		// The point `ahead` metres along the planned route, `lateral` metres from its centre.
		glm::vec3 RoutePoint(const RaceCar& self, const Track& track, float ahead, float lateral, TrackFrame* frameOut) const;

		float CornerSpeed(const RaceCar& self, const Track& track, float lookAhead) const;

		DriverStyle style;
		std::uint32_t rng = 1;
		int plannedPath = 0;	// The branch it means to take next (0: stay on the main loop).
		int decidedBranch = -1; // The branch the last decision was about.
		float laneBias = 0.0f;	// Its own spot across the road, so the pack spreads.
		float dodge = 0.0f;		// Lateral shift to get round what is ahead (smoothed).
		float attackUntil = -1.0f;
		int attackCar = -1;
		bool attackRam = false; // Coming from behind (floored and boosting) rather than side-swiping.
		float reverseUntil = -1.0f;
		float reverseSteer = 0.0f;
		float wobble = 0.0f;
		float wobbleTime = 0.0f;
		glm::vec3 aim{ 0.0f };
		float targetSpeed = 0.0f;
		float boostHold = 0.0f;
	};

} // namespace Game::Racing
