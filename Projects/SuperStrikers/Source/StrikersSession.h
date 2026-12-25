#pragma once

#include "Sim/Match.h"
#include "Sim/Tournament.h"

#include <array>
#include <cstdint>
#include <string>

namespace Swim::Commands
{
	class CommandRegistry;
} // namespace Swim::Commands

// What the menus set up and the match plays: one for the whole program. The lasting parts are
// saved console variables (strikers_rules, strikers_tuning, ...), so they outlive it.
namespace SuperStrikers
{

	enum class PlayMode : std::uint8_t
	{
		Exhibition, // One match.
		Cup,		// Tournament: cup, groups or league.
		Arena,		// Endless training against a goalkeeper.
		Watch,		// Computer against computer, as a broadcast.
	};

	enum class MusicWhen : std::uint8_t
	{
		Off,
		Menus,
		MenusAndReplays,
		Always,
	};

	enum class ArenaDrill : std::uint8_t
	{
		Shooting,  // Alone with the keeper.
		Defenders, // And some in the way.
		Crosses,   // A teammate feeds the ball in.
		Penalties,
	};

	struct Session
	{
		PlayMode Mode = PlayMode::Exhibition;
		int Home = 0;		// The person's side in Exhibition and Arena.
		int Away = 2;
		bool PlayerAway = false;
		bool Manager = false; // The person gives the orders, the computer plays the side.
		int Stadium = 0;	  // -1: the home side's own.
		MatchRules Rules;
		Tuning Tune;
		Weather Sky;
		int PresetIndex = 0;  // Last one applied, -1 changed since.
		ArenaDrill Drill = ArenaDrill::Shooting;
		std::uint32_t Seed = 1;

		Tournament Cup;
		int CupFixture = -1;  // Being played or watched.
		int CupMinutes = 0;	  // 0: as in Rules.

		MusicWhen Music = MusicWhen::MenusAndReplays;
		bool MusicFromStadium = true; // As if from the ground's own speakers.
		bool Replays = true;		  // Of goals.
		bool Prompts = true;		  // Button prompts in play.
		bool PowerBar = true;
		bool Commentary = true;		  // Captions of what happened.
		float CameraShake = 1.0f;	  // 0..1.
		bool Autopilot = false;		  // Test runs: the computer plays the person's side too.

		// The last match, for the results screen.
		bool HasResult = false;
		std::array<int, 2> ResultTeams{};
		std::array<int, 2> ResultScore{};
		std::array<TeamStats, 2> ResultStats{};
		std::vector<GoalRecord> ResultGoals;
		int ResultWinner = -1; // 0, 1 or -1.
		bool ResultSuddenDeath = false;
		int ResultBest = -1;   // Player index.
	};

	Session& CurrentSession();

	// strikers_* variables. Loads them into CurrentSession as they are read from the config.
	void RegisterSession(Swim::Commands::CommandRegistry& commands);

	// After a menu or the pause screen changed something that lasts.
	void SaveSession();

	// Results that last: strikers_career. Matches, wins, goals, cups, the arena's best.
	struct Career
	{
		int Matches = 0;
		int Wins = 0;
		int Goals = 0;
		int SuperGoals = 0;
		int Cups = 0;
		int ArenaBest = 0;
		std::uint32_t CupsWith = 0; // A bit for each team.
	};

	Career& GetCareer();

	// A match setup from the session (CupFixture and all).
	MatchSetup MakeSetup(const Session& session);

} // namespace SuperStrikers
