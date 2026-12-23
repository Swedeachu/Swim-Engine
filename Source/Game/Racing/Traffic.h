#pragma once

#include "Engine/Systems/Physics/PhysicsHandles.h"
#include "Game/Racing/RaceAi.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/Track.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// Civilian traffic on the main loop: both directions, in lanes, at its own pace. Each car is
// a kinematic body until something hits it; then it turns loose (a dynamic wreck that
// tumbles), and later, out of sight, it is put back in a lane somewhere else.
namespace Game::Racing
{

	struct TrafficCar
	{
		BodyStyle Style = BodyStyle::Sedan;
		int Lane = 0;		// Track::LaneOffset lane: >= 0 with the race, < 0 oncoming.
		int Direction = 1;	// +1 with the race, -1 oncoming.
		float Along = 0.0f; // Main-loop distance.
		float Speed = 20.0f;
		float Cruise = 20.0f;
		glm::vec3 HalfExtents{ 1.0f, 0.7f, 2.3f };
		float RideHeight = 0.85f;
		float Mass = 1400.0f;
		bool Heavy = false;
		bool Loose = false;
		float LooseTime = 0.0f;
		float Sink = 0.0f; // Metres a settled wreck in plain view has sunk into the road (clearing it).
		int HitBy = -1;
		float HitTime = -100.0f;
		glm::vec3 Position{ 0.0f };
		glm::vec3 PrevPosition{ 0.0f };
		glm::quat Rotation{ 1, 0, 0, 0 };
		glm::quat PrevRotation{ 1, 0, 0, 0 };
		glm::vec3 Velocity{ 0.0f };
		Engine::BodyHandle Body{};
		entt::entity Entity = entt::null;
		std::array<entt::entity, 4> Wheels{ entt::null, entt::null, entt::null, entt::null }; // Hidden while a wreck (baked in).
		float WheelSpin = 0.0f;
		int Paint = 0;
		bool ShowingWreck = false;

		glm::vec3 Forward() const { return Rotation * glm::vec3(0, 0, -1); }
	};

	class Traffic
	{

	  public:

		// `density` 0..2 (cars per lane per 100 m, roughly 0.5 at 1). Nothing is placed in
		// [clearFrom, clearTo] (the grid).
		void Build(Engine::Scene& scene, const Track& track, float density, std::uint32_t seed, float clearFrom, float clearTo);

		void Destroy(Engine::Scene& scene);

		// `racers`: positions of the racers, for recycling loose cars out of sight.
		void FixedStep(Engine::Scene& scene, const Track& track, float dt, std::span<const glm::vec3> racers);

		void Present(Engine::Scene& scene, float alpha);

		// While on, traffic stops short of [from, from + span] (main-loop metres: the grid
		// before the start) instead of driving through the lined-up racers.
		void SetHold(bool on, float from, float span)
		{
			hold = on;
			holdFrom = from;
			holdSpan = span;
		}

		// Who is watching: wrecks are cleared away once out of this view (or, left in plain
		// sight too long, sunk into the road), so smashed cars never clog the lanes.
		void SetViewer(const glm::vec3& position, std::function<bool(const glm::vec3&)> seen)
		{
			viewer = position;
			viewerSees = std::move(seen);
		}

		// The traffic car of a body, or -1.
		int Find(Engine::BodyHandle body) const;

		// Knocked loose: the car becomes a tumbling wreck with this velocity and spin.
		void Knock(Engine::Scene& scene, int index, const glm::vec3& velocity, const glm::vec3& spin, int hitBy, float time);

		std::vector<TrafficCar>& Cars() { return cars; }

		const std::vector<TrafficCar>& Cars() const { return cars; }

		// Traffic within `radius` of `centre`, for the drivers.
		void AppendObstacles(std::vector<RoadObstacle>& out, const glm::vec3& centre, float radius) const;

	  private:

		void Place(TrafficCar& car, const Track& track) const;

		void MakeBody(Engine::Scene& scene, TrafficCar& car, int index, bool loose, const glm::vec3& velocity, const glm::vec3& spin);

		void SetVisual(Engine::Scene& scene, TrafficCar& car, bool wreck);

		float Random();

		// Whether a car may be put (and be) at `along`: nothing in a gap's flight path, and no bus or
		// truck anywhere near where a jump comes down.
		bool Allowed(const TrafficCar& car, const Track& track, float along) const;

		std::vector<char> landing; // Per LandingStep of the loop: a jump comes down here.
		static constexpr float LandingStep = 5.0f;
		std::vector<TrafficCar> cars;
		std::vector<std::uint64_t> bodyKeys; // Per car: its body's key, for Find.
		Engine::ShapeHandle shapes[static_cast<int>(BodyStyle::Count)]{};
		Engine::PhysicsMaterialHandle material{};
		std::uint32_t rng = 1;
		float length = 1.0f;
		bool hold = false;
		glm::vec3 viewer{ 0.0f };
		std::function<bool(const glm::vec3&)> viewerSees;
		float holdFrom = 0.0f;
		float holdSpan = 0.0f;
	};

} // namespace Game::Racing
