#pragma once

#include "Sim/Match.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Cups and leagues. The fixtures of a round are all played at once: the player's own on the pitch,
// the others in the background (MatchDay), and any of them can be watched.
namespace SuperStrikers
{

	enum class CupFormat : std::uint8_t
	{
		Knockout4,
		Knockout8,
		GroupsThenKnockout, // Twelve sides: four groups of three, then quarter-finals.
		League,				// Everybody plays everybody once.
	};

	struct Fixture
	{
		int Home = -1; // Team; -1 not known yet.
		int Away = -1;
		int Round = 0;
		int Group = -1;	   // Of a group stage; -1 a cup tie or a league match.
		int HomeGoals = 0;
		int AwayGoals = 0;
		int Winner = -1;   // Team; -1 a draw or not played.
		bool Played = false;
		bool SuddenDeath = false;
		int Stadium = 0;
		std::uint32_t Seed = 1;
	};

	struct TableRow
	{
		int Team = 0;
		int Played = 0;
		int Won = 0;
		int Drawn = 0;
		int Lost = 0;
		int For = 0;
		int Against = 0;
		int Points = 0;
	};

	struct Scorer
	{
		int Team = 0;
		int Slot = 0;
		int Goals = 0;
	};

	class Tournament
	{

	  public:

		// `player`: the person's team, or -1 to watch them all.
		void Start(CupFormat format, int player, std::uint32_t seed);

		bool Running() const { return running; }

		bool Finished() const { return finished; }

		int Champion() const { return champion; }

		CupFormat Format() const { return format; }

		int Player() const { return player; }

		// The person's side can still win it (or has a match left to play).
		bool PlayerIn() const;

		int Round() const { return round; }

		int RoundCount() const { return rounds; }

		// "QUARTER-FINALS", "MATCHDAY 3", "GROUP STAGE - ROUND 1".
		std::string RoundName(int which) const;

		const std::vector<Fixture>& Fixtures() const { return fixtures; }

		// Indices into Fixtures() of the round being played.
		std::vector<int> Current() const;

		// The person's fixture in this round, or -1.
		int PlayerFixture() const;

		bool IsKnockout(const Fixture& fixture) const { return format != CupFormat::League && fixture.Group < 0; }

		// A result. Once every fixture of the round has one, Advance moves on.
		void Report(int fixture, const Match& match);
		void Report(int fixture, int homeGoals, int awayGoals, int winner, bool suddenDeath);

		bool RoundDone() const;

		void Advance();

		// Sorted. group -1: the league's.
		std::vector<TableRow> Table(int group = -1) const;

		std::vector<Scorer> TopScorers(int most = 5) const;

		std::string Save() const;
		bool Load(std::string_view text); // False: not one of ours, and nothing changes.

	  private:

		void Pair(int roundIndex, const std::vector<int>& teams);

		CupFormat format = CupFormat::Knockout8;
		int player = -1;
		std::uint32_t seed = 1;
		int round = 0;
		int rounds = 0;
		int champion = -1;
		bool running = false;
		bool finished = false;
		std::array<std::vector<int>, 4> groups{};
		std::vector<Fixture> fixtures;
		std::vector<Scorer> scorers;

	};

} // namespace SuperStrikers
