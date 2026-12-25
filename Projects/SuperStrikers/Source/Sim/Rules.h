#pragma once

#include "Sim/Teams.h"
#include "Sim/Tuning.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace SuperStrikers
{

	enum class GameStyle : std::uint8_t
	{
		Everything,	  // Power-ups and super strikes.
		SuperStrikes,
		PowerUps,
		Classic,	  // Neither, and no captain's moves.
	};

	enum class OutOfPlay : std::uint8_t
	{
		KickIn,
		ThrowIn,
	};

	enum class GoalSize : std::uint8_t
	{
		Small,
		Street,
		Large,
		Full, // Eleven-a-side goals.
	};

	enum class KeeperNerve : std::uint8_t
	{
		StaysHome,
		Sensible, // Up for a corner or a free kick in the dying seconds, a goal behind.
		Bold,	  // The last tenth of the match, whenever level or behind.
		Reckless, // Every set piece.
	};

	enum class TieBreak : std::uint8_t
	{
		SuddenDeath,
		Draw, // Leagues; a cup tie always finds a winner.
	};

	struct MatchRules
	{
		GameStyle Style = GameStyle::Everything;
		bool YellowCards = true;
		bool BlueCards = false;
		bool RedCards = true;
		bool Lawless = true;   // No fouls, no cards, no whistle but the clock's.
		bool Offside = false;
		bool Advantage = true;
		bool Walls = true;	   // The ball stays in: boards and netting all round.
		OutOfPlay Lines = OutOfPlay::KickIn;
		GoalSize Goals = GoalSize::Street;
		KeeperNerve Nerve = KeeperNerve::Sensible;
		TieBreak Tie = TieBreak::SuddenDeath;
		int Minutes = 4;	   // Real minutes, both halves together: 1..20.
		bool Halves = true;	   // A break and a change of... nothing: the sides keep their ends.
		int TeamSize = 5;	   // The keeper included: 3..11.
		int PitchSize = 100;   // Percent of the usual for that many players: 70..150.
		int SuperGoals = 2;	   // What a super strike counts: 1..3.
		int GoalLimit = 0;	   // First to so many wins; 0: none.
		bool LiveClock = false; // The clock stops when the ball is dead.

		bool SuperStrikesOn() const { return Style == GameStyle::Everything || Style == GameStyle::SuperStrikes; }

		bool PowerUpsOn() const { return Style == GameStyle::Everything || Style == GameStyle::PowerUps; }

		bool AbilitiesOn() const { return Style != GameStyle::Classic; }

		bool operator==(const MatchRules&) const = default;
	};

	// Keeps every number in its range.
	MatchRules Sanitize(MatchRules rules);

	struct Weather
	{
		float Rain = 0.0f;	  // 0..1.
		float Snow = 0.0f;
		float Fog = 0.0f;
		float Hour = 20.5f;	  // 0..24.
		float Wind = 2.0f;	  // Metres a second.
		float WindFrom = 0.6f; // Radians: the way it blows.
		float Clouds = 0.4f;
		float Storm = 0.0f;	  // Lightning.

		bool operator==(const Weather&) const = default;
	};

	// The whole game in one press: rules and sliders that turn it into another kind of football.
	struct Preset
	{
		const char* Name;
		const char* Text;
		void (*Apply)(MatchRules& rules, Tuning& tuning);
	};

	std::span<const Preset> Presets();

	std::string SaveRules(const MatchRules& rules);
	void LoadRules(MatchRules& rules, std::string_view text);
	std::string SaveWeather(const Weather& weather);
	void LoadWeather(Weather& weather, std::string_view text);

	// The field itself, from the rules.
	struct Pitch
	{
		float HalfLength = 22.0f;
		float HalfWidth = 13.0f;
		float GoalHalfWidth = 2.1f;
		float GoalHeight = 2.2f;
		float GoalDepth = 1.6f;
		float PostRadius = 0.06f;
		float BoxLength = 6.5f; // The penalty area.
		float BoxHalfWidth = 6.0f;
		float SpotDistance = 6.5f; // Of a penalty, from the line.
		float CircleRadius = 3.6f;
		float WallHeight = 1.3f;   // The boards; above them the netting, up to the roof net.
		float RoofHeight = 9.0f;
		float CornerRadius = 3.0f; // The boards' corners are round: no ball gets stuck there.
		bool Walls = true;

		// The goal a team attacks and the one it guards: x of its line.
		float AttackX(int team) const { return team == 0 ? HalfLength : -HalfLength; }

		static float Side(int team) { return team == 0 ? 1.0f : -1.0f; } // The way it attacks.
	};

	Pitch MakePitch(const MatchRules& rules);

} // namespace SuperStrikers
