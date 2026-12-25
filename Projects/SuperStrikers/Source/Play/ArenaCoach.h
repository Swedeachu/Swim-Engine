#pragma once

#include "Sim/Match.h"
#include "StrikersSession.h"

#include <cstdint>
#include <string>

// Runs the training: sets up one situation after another, says how each one ended and keeps count.
namespace SuperStrikers
{

	class ArenaCoach
	{

	  public:

		void Begin(Match& match, ArenaDrill drill, int best, std::uint32_t seed);

		// Once for every tick, with what happened in it.
		void Tick(Match& match, const std::vector<MatchEvent>& events);

		int Attempts() const { return attempts; }

		int Goals() const { return goals; }

		// In a row.
		int Streak() const { return streak; }

		int Best() const { return best; }

		// How the last attempt ended, and seconds since.
		const std::string& Verdict() const { return verdict; }

		float VerdictAge() const { return age; }

		// The attempt is over, the next one a moment away.
		bool Between() const { return wait > 0.0f; }

	  private:

		void Next(Match& match);

		void End(const char* how, bool goal, float pause);

		void Saved();

		float Dice(float low, float high);

		ArenaDrill drill = ArenaDrill::Shooting;
		int attempts = 0;
		int goals = 0;
		int streak = 0;
		int best = 0;
		std::string verdict;
		float age = 1000.0f;
		float wait = 0.0f;
		float back = 0.0f; // Seconds the keeper's throw still has to get back.
		float lost = 0.0f; // Seconds that the other side has had the ball.
		float struck = -1.0f; // Since the last shot; -1 none.
		std::uint32_t state = 1;

	};

} // namespace SuperStrikers
