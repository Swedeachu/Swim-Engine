#pragma once

#include "Game/ManCat/ManCatInput.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace Game::ManCat
{

	class ManCatGame;

	// Plays Man Cat by itself, for the title screen's demo and to check that freeflow reads
	// well: it travels to the arenas (running, grappling, boosting into glides), then fights
	// the way a good player does: strikes on the rhythm (critical strikes in the window), every
	// signal countered, stuns for the ninjas, ground takedowns, gadgets now and then and the
	// specials whenever the meter allows. It fills the same Controls a player would, so it
	// goes through every rule the player does. With debug logging at level 2 it writes a line
	// of fight statistics after each arena.
	class Autopilot
	{

	  public:

		void Drive(ManCatGame& game, Controls& controls, float realDt);

	  private:

		void Travel(ManCatGame& game, Controls& controls, float realDt);
		void Fight(ManCatGame& game, Controls& controls, float realDt);
		void Aim(ManCatGame& game, Controls& controls, const glm::vec3& direction) const;
		int PickArena(const ManCatGame& game) const;

		float time = 0.0f;
		int destination = -1;
		int lastFought = -1;
		glm::vec3 lastPosition{ 0.0f };
		float stuckClock = 0.0f;
		float progressClock = 0.0f;
		float detour = 0.0f;
		float gadgetClock = 3.0f;
		float counterSeen = -1.0f; // When the current signal first showed.
		float strikeClock = 0.0f;
		float lastPress = 0.0f;
		bool wasFighting = false;
		int counters = 0;
		int missedCounters = 0;
		int hitsTaken = 0;
		int approaches = 0;
		int windups = 0;
		float fightTime = 0.0f;
		std::vector<std::uint8_t> seenStates; // Each enemy's state last frame.
		std::array<int, 6> stats{}; // Best combo, hits, counters, crits, specials, gadgets.
		float lastHealth = 100.0f;
		std::uint32_t rng = 12345u;

	};

} // namespace Game::ManCat
