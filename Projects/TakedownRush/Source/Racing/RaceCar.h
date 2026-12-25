#pragma once

#include "Engine/Systems/Physics/PhysicsHandles.h"
#include "Racing/CarDamage.h"
#include "Racing/RaceTypes.h"
#include "Racing/Track.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	class PhysicsWorld;
} // namespace Engine

// One car: an arcade vehicle on a dynamic box body. Four raycast springs hold it up (so it
// pitches, rolls and lands like a car), while grip, steering, drift and boost act on its
// velocity directly, the way arcade racers make cars obey. It also wrecks (crumpled body,
// tumbling, debris) and respawns on the road.
namespace TakedownRush
{

	// The rotation of a car facing `forward` (-Z) with `up` (+Y).
	glm::quat FrameRotation(const glm::vec3& forward, const glm::vec3& up);

	struct DriveInput
	{
		float Throttle = 0.0f; // 0..1
		float Brake = 0.0f;	   // 0..1; reverses once stopped.
		float Steer = 0.0f;	   // -1 left .. 1 right.
		bool Drift = false;	   // Held: throw the car sideways.
		bool Boost = false;	   // Held: burn boost.
		glm::vec3 WreckRight{ 0.0f }; // Wrecked: the screen's right, which steering pushes the wreck toward (zero: the car's own).
	};

	enum class WreckCause : std::uint8_t
	{
		None,
		Wall,
		Traffic,
		Takedown,
		Rolled,
		OffTrack,
		Eliminated,
	};

	struct CarSetup
	{
		std::string Name;
		int CarType = 0;
		BodyStyle Style = BodyStyle::Coupe;
		CarStats Stats;
		CarLook Look;
		bool Player = false;
	};

	class RaceCar
	{

	  public:

		// Other handling numbers for the car that drives; its body stays as it was made.
		void Retune(const CarStats& stats);

		void Create(Engine::Scene& scene, const CarSetup& setup, const TrackFrame& frame, float lateral, float speed);

		void Destroy(Engine::Scene& scene);

		// Reads the body, then drives it for one fixed step.
		void FixedStep(Engine::Scene& scene, const Track& track, float dt, const DriveInput& input, float time);

		// Moves the visible car between the last two physics poses.
		void Present(Engine::Scene& scene, float alpha, float dt);

		void Wreck(Engine::Scene& scene, WreckCause cause, const glm::vec3& push, float time);

		// Blown up (the crash breaker): crushed flat and burnt black until it respawns.
		void Char(Engine::Scene& scene);

		// Back on the road at a main-loop distance (or where the wreck happened).
		// Back on the road past the crash, in the clearest lane going our way. `avoid`: traffic positions.
		// lead: how far past the current spot to land; step: where to look next when the lane is blocked
		// (negative walks back, so a car warped in behind never ends up ahead).
		void Respawn(Engine::Scene& scene, const Track& track, float time, std::span<const glm::vec3> avoid = {}, float lead = 15.0f, float step = 25.0f);

		// Rubber band and the CPU's skill: scales top speed and acceleration.
		void SetPace(float pace) { this->pace = pace; }

		float GetPace() const { return pace; }

		void AddBoost(float amount);

		// Sets the car moving along its heading at `speed` m/s (a warped-in rival at race pace).
		void Launch(Engine::Scene& scene, float speed);

		// --- State (read by the race, the AI, the camera, the HUD and the audio) -------------
		CarSetup Setup;
		CarTuning Tuning;
		int Index = 0;
		Engine::BodyHandle Body{};

		glm::vec3 Position{ 0.0f };
		glm::quat Rotation{ 1, 0, 0, 0 };
		glm::vec3 Velocity{ 0.0f };
		glm::vec3 AngularVelocity{ 0.0f };
		glm::vec3 PrevPosition{ 0.0f };
		glm::quat PrevRotation{ 1, 0, 0, 0 };
		glm::vec3 PreStepVelocity{ 0.0f }; // Before the last physics step (impact speeds).
		glm::vec3 ImpactDelta{ 0.0f };	   // Horizontal velocity change the last physics step made (crashes).

		float ForwardSpeed = 0.0f;
		float Boost = 0.3f; // 0..1
		bool Boosting = false;
		float BoostTime = 0.0f; // Seconds of the current burn.
		// Burning a full bar right down without letting go, and earning on the way, fills it again.
		bool BurnFromFull = false;
		float BurnEarned = 0.0f;
		int BoostChain = 0;		  // Bars burnt back to back.
		bool BoostChained = false; // Just now (the race takes it).
		bool Drifting = false;
		float DriftDirection = 0.0f;
		float DriftTime = 0.0f;
		float SlipAngle = 0.0f; // Radians between heading and travel.
		int WheelsDown = 0;
		bool Grounded = false;
		float AirTime = 0.0f;
		bool FlightSet = false; // This flight's arc is settled (Track::LimitRise).
		float LastAirTime = 0.0f; // Length of the last jump (set on landing).
		bool JustLanded = false;
		glm::vec3 GroundNormal{ 0, 1, 0 };
		float Steer = 0.0f; // Smoothed.
		bool Braking = false;
		float Throttle = 0.0f;
		float EngineRpm = 0.0f; // 0..1, for the engine sound.
		float Scrape = 0.0f;	// 0..1 grinding along a wall.
		float LongAccel = 0.0f; // Smoothed m/s^2 along the heading (body pitch).
		std::array<float, 4> WheelForce{}; // Last suspension force per wheel (N, debug).
		float LaunchLogged = 0.0f; // Debug: time of the last launch report.
		float LastYawSet = 0.0f;   // Yaw rate (about the ground normal) the drive model set last step.
		// Sliding along a barrier: which one (1 right, -1 left, 0 none) and how far from the road's
		// edge the car was when it touched it.
		int WallSide = 0;
		float WallEdge = 0.0f;
		float BumpTimer = 0.0f;	   // Seconds of strong heading assist left after a knock.
		float BumpKick = 0.0f;	   // Debug: the last knock's yaw spin (rad/s) before absorbing.
		float BumpLogged = 0.0f;   // Debug: time of the last bump report.
		float WrongWay = 0.0f;	   // Seconds facing back down the road (turned round after a moment).
		float HandsOff = 0.0f;	   // Seconds the steering input has been centred.

		bool Wrecked = false;
		bool Charred = false; // Burnt out: crushed and black (WreckFires, the crash breaker).
		float WreckTime = 0.0f;
		WreckCause Cause = WreckCause::None;
		int Wrecks = 0;
		int WreckRule = 0; // Which crash rule fired (logged with the Wrecked event).
		float Damage = 0.0f;	  // Road Rage: 0..1 (1 = totalled).
		float UpsideDown = 0.0f;  // Seconds tipped over.
		float StuckTime = 0.0f;	  // Seconds barely moving while trying to.
		float SnagBudget = 3.0f;  // Slab-snag speed restores left (refills over time).
		float NoProgress = 0.0f;  // Seconds without getting anywhere along the track.
		float ProgressMark = 0.0f;
		float RespawnShield = 0.0f; // Seconds left of no-crash after a respawn.
		bool Invulnerable = false;	// The camera is driving the player (takedown cam): nothing wrecks it.

		TrackLocation Location;
		int FollowPath = 0; // The path the car is on (or committed to).
		// Where two roads split or join and the car is on both: the steering help follows the one the
		// car is pointed down, and only a little, so that neither pulls it off the other.
		bool Junction = false;
		bool OwnWay = false; // The player near a fork: nothing touches the steering but the player.
		glm::vec3 RoadForward{ 0.0f, 0.0f, -1.0f };
		float MainDistance = 0.0f;
		int Lap = 0;
		float Progress = 0.0f; // Laps x length + main distance.
		bool HalfLap = false;
		bool Finished = false;
		float FinishTime = 0.0f;
		bool Eliminated = false;
		int Place = 1;
		int Takedowns = 0;
		int LastHitBy = -1;
		float LastHitTime = -100.0f;
		float LastNearMiss = -100.0f;
		float LastScrapeSpark = 0.0f;

		// The visible car.
		entt::entity BodyEntity = entt::null;
		entt::entity HeadlightEntity = entt::null;
		bool Dark = false; // Night, heavy weather or a tunnel: the headlights are on.
		float Beam = 1.0f; // How bright they are.
		std::array<entt::entity, 4> WheelEntities{ entt::null, entt::null, entt::null, entt::null };
		std::array<float, 4> Compression{};
		float WheelSpin = 0.0f;
		bool ShowingWreck = false;
		bool ShowingBrake = false;

		// Dents and broken windows on this car's own copy of its body.
		CarDamage Damage3d;
		bool DamageChanged = false;
		float LastDent = -100.0f;
		// Glass knocked out since the scene last took it (world space, for the particles).
		std::vector<GlassBit> GlassBits;

		glm::vec3 Forward() const { return Rotation * glm::vec3(0, 0, -1); }

		glm::vec3 Right() const { return Rotation * glm::vec3(1, 0, 0); }

		glm::vec3 Up() const { return Rotation * glm::vec3(0, 1, 0); }

		float Speed() const { return glm::length(Velocity); }

		// Sideways grip (m/s^2) and the yaw rate full steering lock gives at the current speed:
		// the AI steers against the same numbers the car drives with.
		float LateralGrip() const;
		float FullLockYaw() const;

	  private:
		void Suspension(Engine::PhysicsWorld& world, float dt);
		void Drive(Engine::PhysicsWorld& world, float dt, const DriveInput& input, const Track& track);
		void UpdateTrack(const Track& track);
		void SetVisual(Engine::Scene& scene, bool wreck, bool brake);

		// In its paint, or burnt.
		void DressWheels(Engine::Scene& scene);
		void AddGlass(const std::vector<GlassBit>& bits);

		Engine::ShapeHandle shape{};
		Engine::PhysicsMaterialHandle material{};
		CarPaint paint;
		std::array<glm::vec3, 4> wheelLocal{};
		std::array<float, 4> lastHit{};
		float pace = 1.0f;
		// Drift assist: the travel turn rate (rad/s, + right), blended from the plain drift's `raw`
		// toward one that follows the bend ahead and keeps off the barriers, by `strength` (the level)
		// times how much of a corner the road ahead is in the drift's direction (none on a straight).
		// `into` is the steer into the drift (-1..1).
		float AssistedDriftTurn(const Track& track, const glm::vec3& v, const glm::vec3& n, float into, float speed, float raw, float strength) const;

		float restLength = 0.5f;
		float travel = 0.4f;
		float springK = 0.0f;
		float damperC = 0.0f;
		float rayTop = 0.0f;
		int gear = 0; // The fake gearbox behind the engine note.
		float gripRecovery = 1.0f; // Ramps back after a drift.
		float bodyRoll = 0.0f;
		float bodyPitch = 0.0f;
		float rollVelocity = 0.0f;
		float pitchVelocity = 0.0f;
		float bodyYaw = 0.0f;
		float yawVelocity = 0.0f;
	};

	// When data assets of cars were edited: these drive by the new numbers.
	void FollowCarData(std::vector<RaceCar>& cars);

} // namespace TakedownRush
