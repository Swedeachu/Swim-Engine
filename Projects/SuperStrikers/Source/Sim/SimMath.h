#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

// Super Strikers' match simulation. Everything under Strikers/Sim is plain C++ and glm: no engine,
// no renderer, no clock and no global state, so a match runs the same on screen, on a helper
// thread, a hundred times over in a test, and again from the same seed.
//
// The pitch lies on y = 0 round the origin: x along it (the home side, team 0, attacks +x), z
// across it (the broadcast camera stands on +z and looks along -z). Metres, seconds, radians.
namespace SuperStrikers
{

	inline constexpr float Pi = 3.14159265f;
	inline constexpr float TickSeconds = 1.0f / 60.0f;

	// The match's own dice (PCG32): the same seed, the same match, on every platform.
	struct Rng
	{
		std::uint64_t State = 0x853c49e6748fea9bull;

		explicit Rng(std::uint64_t seed = 1) { Seed(seed); }

		void Seed(std::uint64_t seed)
		{
			State = 0;
			Next();
			State += seed * 0x9e3779b97f4a7c15ull + 0xda3e39cb94b95bdbull;
			Next();
		}

		std::uint32_t Next()
		{
			const std::uint64_t old = State;
			State = old * 6364136223846793005ull + 1442695040888963407ull;
			const auto shifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
			const auto turn = static_cast<std::uint32_t>(old >> 59u);
			return (shifted >> turn) | (shifted << ((32u - turn) & 31u));
		}

		float Unit() { return static_cast<float>(Next() >> 8u) * (1.0f / 16777216.0f); } // [0, 1).

		float Range(float low, float high) { return low + (high - low) * Unit(); }

		bool Chance(float probability) { return Unit() < probability; }

		int Below(int count) { return count <= 1 ? 0 : static_cast<int>(Next() % static_cast<std::uint32_t>(count)); }

		// About a normal distribution (mean 0, deviation 1), never past 3.
		float Bell() { return std::clamp((Unit() + Unit() + Unit() + Unit() - 2.0f) * 1.7320508f, -3.0f, 3.0f); }
	};

	inline glm::vec2 Flat(const glm::vec3& v) { return { v.x, v.z }; }

	inline glm::vec3 Ground(const glm::vec2& v, float y = 0.0f) { return { v.x, y, v.y }; }

	inline float Length(const glm::vec2& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

	inline float Dist(const glm::vec2& a, const glm::vec2& b) { return Length(a - b); }

	inline glm::vec2 Unit(const glm::vec2& v, const glm::vec2& otherwise = { 1.0f, 0.0f })
	{
		const float l = Length(v);
		return l > 1.0e-5f ? v / l : otherwise;
	}

	inline float Cross(const glm::vec2& a, const glm::vec2& b) { return a.x * b.y - a.y * b.x; }

	// Heading 0 looks along +x, a quarter turn along +z.
	inline glm::vec2 HeadingVector(float heading) { return { std::cos(heading), std::sin(heading) }; }

	inline float HeadingOf(const glm::vec2& v) { return std::atan2(v.y, v.x); }

	inline float WrapAngle(float a)
	{
		while (a > Pi)
		{
			a -= 2.0f * Pi;
		}

		while (a < -Pi)
		{
			a += 2.0f * Pi;
		}

		return a;
	}

	inline float TurnToward(float from, float to, float most) { return WrapAngle(from + std::clamp(WrapAngle(to - from), -most, most)); }

	inline float Saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }

	inline float Mix(float a, float b, float t) { return a + (b - a) * t; }

	inline float SmoothStep(float low, float high, float v)
	{
		const float t = Saturate((v - low) / (high - low));
		return t * t * (3.0f - 2.0f * t);
	}

	// The point of the segment a-b nearest to p, as a share of the way along it.
	inline float NearestShare(const glm::vec2& a, const glm::vec2& b, const glm::vec2& p)
	{
		const glm::vec2 ab = b - a;
		const float l2 = glm::dot(ab, ab);
		return l2 > 1.0e-8f ? Saturate(glm::dot(p - a, ab) / l2) : 0.0f;
	}

} // namespace SuperStrikers
