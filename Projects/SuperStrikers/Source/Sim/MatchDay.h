#pragma once

#include "Sim/Match.h"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Several matches at once: the one on the pitch in front of the person and all the others of the
// round, played on a helper thread at the same pace. Any of them can be picked to watch; what is
// on the main pitch then goes on in the background.
namespace SuperStrikers
{

	class MatchDay
	{

	  public:

		struct Channel
		{
			int Fixture = -1;
			std::array<int, 2> Teams{};
			std::array<int, 2> Score{};
			float Minute = 0.0f;
			int Half = 1;
			bool Over = false;
			int Heat = 0; // How much is going on: goals and shots lately.
		};

		// A goal somewhere else.
		struct Flash
		{
			int Channel = -1;
			int Team = 0; // 0 home, 1 away.
			int Slot = -1; // The scorer's.
			bool Final = false; // Not a goal: it is over.
			std::array<int, 2> Score{};
		};

		MatchDay() = default;
		~MatchDay();
		MatchDay(const MatchDay&) = delete;
		MatchDay& operator=(const MatchDay&) = delete;

		// Before Begin.
		void Add(int fixture, const MatchSetup& setup);

		int Count() const { return static_cast<int>(rows.size()); }

		// Starts the helper. `live`: the channel the caller steps itself, or -1.
		void Begin(int live);

		void End();

		// The channel on the main pitch. The caller alone steps it, on the caller's thread.
		int Live() const { return live; }

		Match* LiveMatch() { return live >= 0 ? rows[static_cast<std::size_t>(live)]->Game.get() : nullptr; }

		// Hands the live one back and takes another. Waits for at most one background step.
		void Watch(int channel);

		// Seconds of play the others may now go on by.
		void Advance(float seconds);

		// The rest of them to the end, as fast as it goes. Finished() tells when.
		void Hurry() { hurry = true; }

		// All but the live one are over.
		bool OthersOver() const;

		Channel Info(int channel) const;

		// The latest picture of a background match, for a small screen.
		MatchSnapshot Picture(int channel) const;

		std::vector<Flash> TakeFlashes();

		// Once it is over.
		const Match& Result(int channel) const { return *rows[static_cast<std::size_t>(channel)]->Game; }

	  private:

		struct Row
		{
			int Fixture = -1;
			std::unique_ptr<Match> Game;
			mutable std::mutex Lock; // Held while it steps.
			Channel Info;
			MatchSnapshot Seen;
			float Hot = 0.0f;
		};

		void Work(const std::stop_token& stop);
		void StepRow(Row& row, int index, int ticks);
		static void Fill(Row& row);

		std::vector<std::unique_ptr<Row>> rows;
		int live = -1;
		std::atomic<int> liveNow{ -1 };
		std::atomic<float> owed{ 0.0f };
		std::atomic<bool> hurry{ false };
		mutable std::mutex flashLock;
		std::vector<Flash> flashes;
		std::jthread worker;

	};

} // namespace SuperStrikers
