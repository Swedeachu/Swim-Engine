#pragma once

#include "Racing/GrandPrix.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Shared data of the arcade racer (Takedown Rush): car stats, game modes and the session the
// menu hands to the race.
namespace TakedownRush
{

	enum class GameMode : std::uint8_t
	{
		Race,		// Laps, first over the line wins.
		RoadRage,	// Endless laps; reach the takedown target.
		Eliminator, // Last place is out at the end of every lap.
	};

	const char* ModeName(GameMode mode);

	struct Session;

	// "RACE", or "GRAND PRIX  -  RACE 2 OF 3".
	std::string EventName(const Session& session);

	// Every stat is 0 .. 10. The car types ship with balanced sets (about 30 in all); the garage
	// sliders can push any of them to 10.
	struct CarStats
	{
		float Speed = 6.0f;		   // Top speed.
		float Acceleration = 6.0f; // How fast it gets there.
		float Handling = 6.0f;	   // Grip and turn rate.
		float Strength = 6.0f;	   // Mass and takedown power; resists being pushed.
		float Boost = 6.0f;		   // Boost speed, bar length and how fast it fills.

		float Total() const { return Speed + Acceleration + Handling + Strength + Boost; }
		float& operator[](int index);
		float operator[](int index) const;
		bool operator==(const CarStats&) const = default;
		static constexpr int Count = 5;
		static const char* Name(int index);
	};

	// What a car is built from, its shape and its sound.
	enum class BodyStyle : std::uint8_t
	{
		Hatch,
		Coupe,
		Muscle,
		Super,
		HotRod,
		Monster,
		Pickup,
		Rally,
		GrandTourer,
		Interceptor,
		// Traffic only.
		Sedan,
		Van,
		Bus,
		Truck,
		Taxi,
		Count
	};

	struct CarType
	{
		const char* Name;
		const char* Tagline;
		BodyStyle Style;
		CarStats Stats;
		float EnginePitch; // Engine sound base pitch.
	};

	inline constexpr int CarTypeCount = 10;
	const CarType& GetCarType(int index);
	int GetCarPaint(int index); // The paint it comes in.

	// Paints the garage offers (sRGB 0..1).
	inline constexpr int PaintCount = 12;
	inline constexpr int WonPaintCount = 10; // After those: one for each map, won by finding everything on it.
	glm::vec3 GetPaint(int index);
	const char* PaintName(int index);

	// How the paint is laid on.
	enum class PaintFinish : std::uint8_t
	{
		Gloss,	  // Plain colour under a deep lacquer.
		Metallic, // Bright flake, dark at the edges.
		Pearl,	  // Fine flake, a second tint at the edges.
		Candy,	  // Tinted lacquer over bright metal.
		Satin,
		Matte,
		Chrome,
		Shift, // Another colour altogether from the side.
		Count
	};

	// Which accents a car wears, in its second colour.
	enum class CarAccents : std::uint8_t
	{
		Factory, // What suits the model.
		None,
		Stripes,
		Flash, // Down the sides.
		TwoTone,
		StripesAndFlash,
		Count
	};

	enum class RimColor : std::uint8_t
	{
		Silver,
		Gunmetal,
		Black,
		Gold,
		Bronze,
		Body,
		Accent,
		Count
	};

	// A car's paint job. -1: the usual one for the paint.
	struct CarLook
	{
		int Paint = 0;
		int Finish = -1;
		CarAccents Accents = CarAccents::Factory;
		int AccentPaint = -1;
		int Rims = -1;

		bool operator==(const CarLook&) const = default;
	};

	PaintFinish FinishOf(const CarLook& look);
	RimColor RimsOf(const CarLook& look);
	glm::vec3 AccentColorOf(const CarLook& look);
	std::string LookKey(const CarLook& look); // Names its material.
	const char* FinishName(PaintFinish finish);
	const char* AccentsName(CarAccents accents);
	const char* RimName(RimColor rims);

	// Physical numbers derived from stats.
	struct CarTuning
	{
		float TopSpeed = 60.0f;		  // m/s without boost.
		float BoostSpeed = 75.0f;	  // m/s while boosting.
		float Accel = 14.0f;		  // m/s^2 at low speed.
		float BoostAccel = 18.0f;	  // m/s^2 extra while boosting.
		float Grip = 9.0f;			  // Lateral velocity decay per second.
		float TurnRate = 1.9f;		  // rad/s at full lock around 25 m/s.
		float Mass = 1500.0f;		  // kg.
		float TakedownPower = 1.0f;	  // Multiplies what hits do to others.
		float BoostCapacity = 1.0f;	  // Bar length (1 = base; takedowns extend it).
		float BoostFill = 1.0f;		  // Multiplies boost earned.
		float BoostDrain = 0.28f;	  // Bar per second while boosting.
		glm::vec3 HalfExtents{ 0.95f, 0.55f, 2.2f };
		float WheelRadius = 0.36f;
		float RideHeight = 0.7f;	  // Box centre above the ground at rest (half height + clearance).
	};

	CarTuning MakeTuning(const CarStats& stats, BodyStyle style, int car); // `car`: whose handling numbers.

	// Size of the collision box of a body style (half extents, metres).
	glm::vec3 BodyHalfExtents(BodyStyle style);
	float BodyWheelRadius(BodyStyle style);

	// Ground clearance under the collision box at rest.
	float BodyClearance(BodyStyle style);

	// Where the wheel centres sit (x and z, local), front pair first: front-left,
	// front-right, rear-left, rear-right. y is the wheel centre at rest.
	std::vector<glm::vec3> WheelPositions(BodyStyle style);

	// The fastest the wheels are shown turning (rad/s). The true rate at racing speed (200+)
	// strobes against the frame rate and reads as parked wheels; this reads as spinning hard
	// (at high frame rates; doubled from 24 on request).
	inline constexpr float VisibleWheelRate = 48.0f;

	// Advances a wheel's shown spin angle for `speed` m/s along the car.
	inline float SpinWheel(float angle, float speed, float radius, float dt)
	{
		const float rate = 2.0f * speed / (radius > 0.2f ? radius : 0.2f);
		return angle + (rate > VisibleWheelRate ? VisibleWheelRate : (rate < -VisibleWheelRate ? -VisibleWheelRate : rate)) * dt;
	}

	enum class Difficulty : std::uint8_t
	{
		Easy,
		Normal,
		Hard
	};

	// What the menu asks the race for.
	// One finisher as the podium shows it.
	struct PodiumEntry
	{
		std::string Name;
		BodyStyle Style = BodyStyle::Coupe;
		glm::vec3 Paint{ 0.8f, 0.1f, 0.1f };
		CarLook Look;
		int Takedowns = 0;
		float Time = 0.0f;		// Below 0: never finished.
		bool Estimated = false; // Still on its way: the time it is on course for.
		bool Player = false;
		int Car = -1;	// Its index in the race.
		int Points = 0; // In a finished Grand Prix.
	};

	struct Session
	{
		GameMode Mode = GameMode::Race;
		int Track = 0;
		int Route = 0; // Which way round it (GetRouteCount).
		int CarType = 0;
		CarStats Stats = GetCarType(0).Stats;
		CarLook Look;
		int Laps = 3;
		int TakedownTarget = 10; // Road Rage.
		int Opponents = 5;
		Difficulty Level = Difficulty::Normal;
		float TrafficDensity = 1.0f; // 0 .. 2.
		bool Autopilot = false;		 // The player's car drives itself (CPU), for test runs.
		bool Totalling = false;		 // Road Rage: crashes add damage and a totalled car ends the event.
		std::uint32_t Seed = 1;
		GrandPrix Cup;

		// Results of the last event (the menu shows them).
		bool HasResult = false;
		int ResultPlace = 0;
		int ResultTakedowns = 0;
		float ResultTime = 0.0f;
		std::string ResultHeadline;
		std::vector<PodiumEntry> Standings; // Everyone, in finishing order.
	};

	Session& CurrentSession();

	// km/h or mph.
	bool UseMph();
	void SetUseMph(bool mph);

	std::string FormatTime(float seconds);
	std::string Ordinal(int place); // 1 -> "1ST".

} // namespace TakedownRush
