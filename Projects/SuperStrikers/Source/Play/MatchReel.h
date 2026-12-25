#pragma once

#include "Sim/MatchTypes.h"

#include <cstdint>
#include <vector>

// The last seconds of a match, tick by tick: what replays are made of.
namespace SuperStrikers
{

	// Between two ticks that follow each other: t 0 the first, 1 the second. What cannot be in
	// between (who has the ball, what somebody is doing) is the second's.
	MatchSnapshot Blend(const MatchSnapshot& a, const MatchSnapshot& b, float t);

	// The second does not follow from the first: everybody is somewhere else.
	bool IsCut(const MatchSnapshot& a, const MatchSnapshot& b);

	class MatchReel
	{

	  public:

		static constexpr std::size_t Seconds = 14;

		void Clear();

		void Add(const MatchSnapshot& snapshot);

		bool Empty() const { return count == 0; }

		std::uint32_t First() const;

		std::uint32_t Last() const;

		// The nearest there is.
		MatchSnapshot At(double tick) const;

	  private:

		const MatchSnapshot& Of(std::uint32_t tick) const;

		std::vector<MatchSnapshot> ring;
		std::size_t next = 0;
		std::size_t count = 0;

	};

} // namespace SuperStrikers
