#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace TakedownRush
{

	struct Session;

	// A cup: up to ten races against the same rivals, points after each one, and the finishing
	// order as the next race's grid. Every race is a normal Race event; the session holds this
	// from one to the next.
	struct GrandPrix
	{
		enum class Venue : std::uint8_t
		{
			OneMap,	 // Every race on one map, a different way round it each time.
			Several, // The player's own list.
			Random,	 // Drawn when the cup starts.
		};

		static constexpr int MostRaces = 10;

		struct Round
		{
			int Track = 0;
			int Route = 0;
		};

		// By car index in the race: 0 is the player.
		struct Driver
		{
			std::string Name;
			int Points = 0;
			int Earned = 0; // In the race just run.
			int Wins = 0;
			int Takedowns = 0;
		};

		bool On = false;
		int Races = 3;
		Venue Where = Venue::Several;
		std::array<Round, MostRaces> Picks{}; // What the player chose (OneMap: only the first one's track).
		std::vector<Round> Rounds;			  // What is being raced.
		int Current = 0;					  // Races done.
		std::uint32_t Seed = 1;				  // The same rivals all the way through.
		std::vector<Driver> Drivers;
		std::vector<int> Grid;	// Car indices, pole first; empty: the usual grid.
		std::vector<int> Table; // Car indices, the leader first.

		bool Last() const { return Current >= static_cast<int>(Rounds.size()); }
	};

	// For 1st, 2nd, ...: 10, 7, 5, 3, 1, then nothing.
	int PointsFor(int place);

	const char* VenueName(GrandPrix::Venue venue);

	// A different map for each race to begin with.
	void DefaultPicks(GrandPrix& cup);

	// Draws the rounds, clears the table and points the session at the first race.
	void StartCup(Session& session, std::uint32_t seed);

	// The race in session.Standings is over: points, the table, the next grid. Counts it as done.
	void ScoreRace(Session& session);

	// Points the session at the next race.
	void NextRace(Session& session);

	// The final table in place of the last race's standings, for the podium.
	void CrownChampion(Session& session);

} // namespace TakedownRush
