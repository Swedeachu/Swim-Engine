#pragma once

#include <algorithm>
#include <cmath>

// Curves and following, for motion made in code.
namespace Engine
{

	// 0 .. 1 with a soft start and end. Outside of that it stays at the ends.
	inline float Smooth01(float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// The same from `low` to `high`.
	inline float SmoothStep(float low, float high, float value) { return Smooth01((value - low) / (high - low)); }

	// Fast at first, then settling.
	inline float EaseOut(float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return 1.0f - (1.0f - t) * (1.0f - t);
	}

	// How much of the way to its goal something goes in `dt` that follows at `rate` (per second):
	// value += (goal - value) * FollowShare(rate, dt). The same at any frame rate.
	inline float FollowShare(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }

	// At most `step` closer.
	inline float MoveToward(float value, float goal, float step)
	{
		return value < goal ? std::min(value + step, goal) : std::max(value - step, goal);
	}

	// Into 0 .. length: places along a loop. A length of zero or less changes nothing.
	inline float WrapLength(float value, float length)
	{
		if (length <= 0.0f)
		{
			return value;
		}

		value = std::fmod(value, length);
		return value < 0.0f ? value + length : value;
	}

} // namespace Engine
