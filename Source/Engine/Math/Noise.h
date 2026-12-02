#pragma once

#include "Engine/Utility/RandomUtils.h"

#include <glm/glm.hpp>

#include <cmath>
#include <cstdint>

// Noise for what is made in code, the same on every run, platform and thread.
namespace Engine
{

	// HashCoords as 0 .. 1.
	inline float HashUnit(std::int32_t x, std::int32_t y, std::uint32_t seed = 0)
	{
		return static_cast<float>(HashCoords(x, y, seed) & 0xffffu) / 65535.0f;
	}

	// Value noise, 0 .. 1, over a tile (u and v, 0 .. 1) that repeats without a seam. Each
	// number of cells has its own pattern.
	inline float TileNoise(float u, float v, int cells)
	{
		const float x = u * static_cast<float>(cells);
		const float y = v * static_cast<float>(cells);
		const int ix = static_cast<int>(std::floor(x));
		const int iy = static_cast<int>(std::floor(y));
		const float fx = glm::smoothstep(0.0f, 1.0f, x - static_cast<float>(ix));
		const float fy = glm::smoothstep(0.0f, 1.0f, y - static_cast<float>(iy));
		const auto at = [&](int cx, int cy)
		{
			return HashUnit((cx % cells + cells) % cells + cells * 31, (cy % cells + cells) % cells);
		};
		return glm::mix(glm::mix(at(ix, iy), at(ix + 1, iy), fx), glm::mix(at(ix, iy + 1), at(ix + 1, iy + 1), fx), fy);
	}

} // namespace Engine
