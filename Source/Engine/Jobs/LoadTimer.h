#pragma once

#include <chrono>
#include <iostream>

namespace Swim::Jobs
{

	// Prints how long the parts of a load held up the main thread, for a game's own log switch.
	// Costs one comparison when off.
	class LoadTimer
	{

	  public:

		LoadTimer(const char* game, const char* load, bool on) : game(game), name(on ? load : nullptr)
		{
			if (name)
			{
				start = last = std::chrono::steady_clock::now();
			}
		}

		~LoadTimer()
		{
			last = start;
			Mark("total");
		}

		LoadTimer(const LoadTimer&) = delete;

		LoadTimer& operator=(const LoadTimer&) = delete;

		// The time since the last mark (or the start), under a name.
		void Mark(const char* part)
		{
			if (name)
			{
				const auto now = std::chrono::steady_clock::now();
				std::cout << '[' << game << "] load " << name << ": " << part << ' ' << std::chrono::duration<double, std::milli>(now - last).count() << " ms\n";
				last = now;
			}
		}

	  private:

		const char* game;
		const char* name; // Null: off.
		std::chrono::steady_clock::time_point start;
		std::chrono::steady_clock::time_point last;

	};

} // namespace Swim::Jobs
