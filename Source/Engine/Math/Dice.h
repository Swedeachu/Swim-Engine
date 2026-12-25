#pragma once

#include <algorithm>
#include <cstdint>

namespace Engine
{

	// Small, quick random numbers (xorshift) that are the same on every machine and compiler, unlike
	// the distributions of <random>. Not for anything secret.
	struct Dice
	{
		std::uint32_t State = 1; // Never zero.

		constexpr Dice() = default;

		constexpr explicit Dice(std::uint32_t seed) : State(seed ? seed : 1u) {}

		// 0 .. 1, without the 1.
		float Next()
		{
			State ^= State << 13;
			State ^= State >> 17;
			State ^= State << 5;
			return static_cast<float>(State & 0xffffffu) / 16777216.0f;
		}

		float Range(float low, float high) { return low + (high - low) * Next(); }

		// 0 .. count - 1.
		int Pick(int count) { return std::min(static_cast<int>(Next() * static_cast<float>(count)), count - 1); }

		bool Chance(float share) { return Next() < share; }
	};

} // namespace Engine
