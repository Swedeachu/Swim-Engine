#pragma once

#include "Racing/RaceAi.h"
#include "Racing/RaceCar.h"
#include "Racing/RaceTypes.h"
#include "Racing/Track.h"
#include "Racing/Traffic.h"
#include "Engine/Math/Dice.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// The rules of a race: the grid, laps and places, the three modes, collisions between cars
// and with traffic (takedowns, revenge, traffic checks, shunts, wall crashes), boost earned
// by driving dangerously, respawns and the rubber band. Everything it notices it reports as
// events, which the HUD, the cameras and the sound turn into a show.
namespace TakedownRush
{

	enum class RacePhase : std::uint8_t
	{
		Intro,	   // Camera fly-by over the grid.
		Countdown, // 3, 2, 1.
		Racing,
		Finished, // The player is done (finished, eliminated, totalled, or the target reached).
	};

	enum class RaceEventKind : std::uint8_t
	{
		Countdown, // Value: 3, 2, 1.
		Go,
		Takedown,	  // Car took Other down. Value: 0 slam, 1 traffic takedown, 2 wall/psych-out, 3 crash breaker.
		Revenge,	  // Car took down the rival who last took it down.
		Wrecked,	  // Car wrecked (Cause).
		TrafficCheck, // Car punted traffic.
		NearMiss,
		Oncoming, // Value: seconds of oncoming driving so far.
		Drift,	  // Value: seconds of the drift (at its end).
		Air,	  // Value: seconds in the air.
		Stunt,	  // The player took off over a gap. Other: which of the track's stunts.
		StuntDone, // And landed on the far side. Other: which.
		Shunt,	  // Car bumped Other.
		Impact,	  // Sparks and a bang: Position, Value = strength 0..1.
		Scrape,	  // Car grinding a wall at Position.
		Lap,	  // Car started lap Value (1-based).
		FinalLap,
		Eliminated,
		Finished, // Value: place.
		Respawn,
		BoostFull,
		Totalled, // Road Rage: the player's car is beyond repair.
		TargetReached,
		BoostChain,	  // The player burnt a full bar and earned the next one. Value: how many in a row.
		Shielded,	  // The blast reached Other, who caused the crash: no harm done to it.
		CrashBreaker, // The player's wreck went off. Value: racers caught, Other: traffic caught.
	};

	struct RaceEvent
	{
		RaceEventKind Kind = RaceEventKind::Go;
		int Car = -1;
		int Other = -1;
		float Value = 0.0f;
		WreckCause Cause = WreckCause::None;
		glm::vec3 Position{ 0.0f };
		float Time = 0.0f;
	};

	class RaceDirector
	{

	  public:

		void Start(Engine::Scene& scene, const Session& session, const Track& track);

		// The same in two parts for a loading screen: the grid a car at a time (true once all are there),
		// then the traffic.
		bool StartGrid(Engine::Scene& scene, const Session& session, const Track& track);

		void StartTraffic(Engine::Scene& scene);

		void Stop(Engine::Scene& scene);

		// Cars whose data assets were edited drive by the new numbers at once.
		void FollowData() { FollowCarData(cars); }

		// One fixed step: drivers think, cars drive, then the last physics step's contacts are judged.
		void FixedStep(Engine::Scene& scene, float dt, const DriveInput& playerInput);

		void Present(Engine::Scene& scene, float alpha, float dt);

		// Events since the last call (oldest first).
		std::vector<RaceEvent> TakeEvents();

		// Hand the countdown on (the intro is over).
		void BeginCountdown();

		// The player's car drives itself (autopilot runs, or a cinematic camera is up).
		void SetPlayerAutopilot(bool value) { playerAutopilot = value; }

		bool IsPlayerAutopilot() const { return playerAutopilot || session.Autopilot; }

		// --- State -----------------------------------------------------------------------------
		RacePhase Phase() const { return phase; }

		float RaceTime() const { return raceTime; }

		float CountdownLeft() const { return countdown; }

		float Time() const { return time; }

		std::vector<RaceCar>& Cars() { return cars; }

		const std::vector<RaceCar>& Cars() const { return cars; }

		RaceCar& Player() { return cars[static_cast<std::size_t>(player)]; }

		const RaceCar& Player() const { return cars[static_cast<std::size_t>(player)]; }

		int PlayerIndex() const { return player; }

		const std::vector<int>& Order() const { return order; } // Car indices by place.

		int Laps() const { return laps; }

		// The lap the car is on (1-based), clamped to the race length.
		int LapOf(const RaceCar& car) const;

		const Session& GetSession() const { return session; }

		const Track& GetTrack() const { return *track; }

		Traffic& GetTraffic() { return traffic; }

		const Traffic& GetTraffic() const { return traffic; }

		const CpuDriver& Driver(int car) const { return drivers[static_cast<std::size_t>(car)]; }

		// The car that last took the player down (Revenge target), or -1.
		int PlayerRival() const { return rivalOf.empty() ? -1 : rivalOf[static_cast<std::size_t>(player)]; }

		float OncomingTime() const { return oncomingTime; }

		float DriftTime() const { return driftTime; }

		// Finished results (placed order, takedowns, times), for the podium.
		bool ResultsReady() const { return phase == RacePhase::Finished; }

		std::string Headline() const { return headline; }

		// How long after the player the others are still timed for real.
		static constexpr float LiveFinish = 8.0f;

		// Whoever is still out gets the time it was on course for: the results no longer change.
		void SettleResults();

		// --- Crash breaker ------------------------------------------------------------------------
		// The player's crash opens in slow motion with the wreck still steerable. Until the fuse
		// runs out the player can set it off, wrecking every rival and traffic car near it (each
		// rival a takedown, everything caught paying out boost for the respawn), or respawn at once.
		static constexpr float BreakerFuse = 1.6f;	  // Game seconds to detonate (slow motion: ~5.5 s on screen).
		static constexpr float BreakerRadius = 17.0f; // Metres the blast reaches.

		// The player's wreck is in the crash breaker sequence (before or after the blast).
		bool BreakerOn() const { return breakerArmed && Player().Wrecked; }

		// The blast can still be set off.
		bool BreakerReady() const { return BreakerOn() && !breakerFired; }

		// Who put the player there, or -1: the blast does nothing to that car.
		int BreakerImmune() const { return BreakerOn() ? breakerImmune : -1; }

		// Metres back down the road the player starts again from after a crash.
		static constexpr float SetBack = 20.0f;

		// 0..1 of the fuse left.
		float BreakerFuseLeft() const { return BreakerReady() ? std::clamp(1.0f - Player().WreckTime / BreakerFuse, 0.0f, 1.0f) : 0.0f; }

		// Asked from the frame loop; acted on at the next fixed step.
		void Detonate() { detonateRequested = true; }

		void RequestRespawn() { respawnRequested = true; }

		// Test runs: wreck the player where it is (a crash breaker opens).
		void WreckPlayer(Engine::Scene& scene);

	  private:

		void SpawnGrid(Engine::Scene& scene);

		// The session's standings as they are now, times for cars still on the road estimated.
		void WriteStandings();

		bool resultsSettled = false;
		float playerFinish = 0.0f;

		void UpdateProgress(RaceCar& car, float dt);

		void UpdatePlaces();

		void UpdatePace(float dt);

		// The player after a contact: no spin from the knock (only the yaw the driver asked for).
		// Two or more rays across the car find a wall face square across its way.
		bool BluntWallAhead(Engine::Scene& scene, const RaceCar& car, const glm::vec3& travel, float dt) const;

		// Nose first into any face of a bus or truck, judged along the closing velocity.
		void RamTraffic(const RaceCar& car, DriveInput& input);

		// Where the things to smash stand, for that test.
		std::vector<glm::vec3> loose;
		const Track* looseTrack = nullptr; // racing_ram_test.
		void RamWallEnd(const RaceCar& car, const glm::vec3& nose, const glm::vec3& right, DriveInput& input);
		float ramSaid = -1.0f;
		bool HeavyHeadOn(const RaceCar& car, const TrafficCar& other, float dt) const;

		void Steady(Engine::Scene& scene, RaceCar& car);

		// Back to `keep` of the speed before the last step, plus a shove (m/s).
		void KeepPace(Engine::Scene& scene, RaceCar& car, float keep, const glm::vec3& shove);

		void JudgeContacts(Engine::Scene& scene);

		void JudgeDanger(Engine::Scene& scene, RaceCar& car, float dt);

		// Near-miss assist: eases a car sideways when traffic or a wreck would only clip it.
		void AvoidAssist(Engine::Scene& scene, RaceCar& car, float dt);

		void CarHitCar(Engine::Scene& scene, int a, int b, const glm::vec3& position);

		// Every step: a racer leaning on traffic is freed (small cars blasted away, buses and
		// trucks slid off sideways) instead of being held or shoved backwards by it.
		void Unpin(Engine::Scene& scene);

		// Rivals left far behind, out of sight, are brought back up behind the player.
		void CatchUp(Engine::Scene& scene);
		// Whether the race camera can see `position` (closer than `range` metres, on screen with a margin).
		bool OnScreen(Engine::Scene& scene, const glm::vec3& position, float range) const;
		// Puts a rival on the main road at race progress `target`, rolling at `speed`. `step` is where
		// the lane hunt looks next when the spot is blocked (negative: further back, never forward).
		void PlaceRival(Engine::Scene& scene, RaceCar& car, float target, float speed, float step, std::vector<glm::vec3>& avoid);
		// Progress of the first stretch from `from` metres behind the player (going back) the camera can't see.
		float HiddenBehind(Engine::Scene& scene, float from) const;
		// 1 for most of a race, easing to 0 over the last part of the final lap: no help at the death.
		float LateTaper() const;
		// A rival back from a crash where the player would see it pop up: placed out of view instead.
		bool HideRespawn(Engine::Scene& scene, RaceCar& car, std::vector<glm::vec3>& avoid);

		// While the takedown camera drives the player: no crashes, speed held, kept on the road.
		void GodMode(Engine::Scene& scene, RaceCar& car, float dt);

		void CarHitTraffic(Engine::Scene& scene, int car, int trafficIndex, const glm::vec3& position);

		void Takedown(Engine::Scene& scene, int attacker, int victim, int kind, const glm::vec3& push);

		void OnWrecked(Engine::Scene& scene, int car);

		void Respawns(Engine::Scene& scene);

		// Sets the player's wreck off when asked (and still in time).
		void CrashBreaker(Engine::Scene& scene);

		void CheckModeRules(Engine::Scene& scene);

		void FinishPlayer(const std::string& line);

		void Emit(RaceEventKind kind, int car, int other = -1, float value = 0.0f, const glm::vec3& position = glm::vec3(0.0f));

		int CarOf(Engine::BodyHandle body) const;

		Session session;
		const Track* track = nullptr;
		float length = 1.0f;
		std::vector<RaceCar> cars;
		std::vector<CpuDriver> drivers;
		std::vector<std::uint64_t> carKeys;
		std::vector<int> rivalOf;		  // Per car: who last took it down.
		std::vector<float> lastMain;	  // Per car: main distance last step.
		std::vector<float> contactUntil;  // Per car: touched a car or traffic this step (no wall check).
		std::vector<float> pairCooldown;  // cars x cars.
		std::vector<bool> wasWrecked;
		std::vector<int> eliminatedOrder; // First out first.
		std::vector<int> order;
		Traffic traffic;
		std::vector<RoadObstacle> obstacles;
		std::vector<RaceEvent> events;
		RacePhase phase = RacePhase::Intro;
		float stepDt = 1.0f / 60.0f; // The fixed step whose contacts are being judged.
		float time = 0.0f;
		float raceTime = 0.0f;
		float countdown = 0.0f;
		int lastCount = 4;
		int player = 0;
		int laps = 3;
		int leaderLap = 0;
		bool playerAutopilot = false;
		int stuntFlying = -1; // The gap the player is over.
		float godSpeed = 0.0f;   // Speed the player is held at while the camera drives.
		float godLinger = 0.0f;  // Seconds of no-crash left after the camera hands back.
		float playerPace = 0.0f; // The player's speed, smoothed: what the rivals race against.
		std::vector<float> catchUpAt; // Per car: no catch-up warp before this time.
		float flockAt = 0.0f;		  // Road Rage: no new flock before this time.
		std::vector<float> unpinCooldown; // Per traffic car: no re-knock before this time.
		std::vector<float> trafficImpactAt; // Per racer: last traffic impact event (no stinging repeats).
		float oncomingTime = 0.0f;
		float oncomingReported = 0.0f;
		float driftTime = 0.0f;
		bool boostWasFull = false;
		std::vector<int> nearMissCooldown; // Per traffic car: steps until it can count again.
		Engine::Dice dice;
		std::string headline;
		bool breakerArmed = false;		// The player's current wreck is a crash breaker.
		bool breakerFired = false;
		int breakerImmune = -1;
		float knockedAt = -100.0f; // When a car or traffic last touched the player.
		float breakerFiredAt = 0.0f;	// The wreck's WreckTime when it went off.
		bool detonateRequested = false;
		bool respawnRequested = false;
	};

} // namespace TakedownRush
