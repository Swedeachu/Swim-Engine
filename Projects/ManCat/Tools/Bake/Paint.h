#pragma once

#include "Engine/Systems/Tooling/ImageEncoding.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>

// What the painted pictures of Port Feline are made with.
namespace ManCat::Bake
{

	using Picture = Swim::Tooling::Image;
	using Pictures = std::map<std::string, Picture>;

	// --- Noise ----------------------------------------------------------------------------

	inline float Hash(int x, int y, int seed)
	{
		std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(seed) * 2246822519u;
		h = (h ^ (h >> 13)) * 1274126177u;
		h ^= h >> 16;
		return float(h & 0xffffffu) / float(0xffffff);
	}

	inline float Smooth(float t)
	{
		return t * t * (3.0f - 2.0f * t);
	}

	inline float Noise(float x, float y, int seed)
	{
		const int ix = int(std::floor(x));
		const int iy = int(std::floor(y));
		const float fx = Smooth(x - float(ix));
		const float fy = Smooth(y - float(iy));
		return glm::mix(glm::mix(Hash(ix, iy, seed), Hash(ix + 1, iy, seed), fx), glm::mix(Hash(ix, iy + 1, seed), Hash(ix + 1, iy + 1, seed), fx), fy);
	}

	// Tiling noise (period in cells).
	inline float TileNoise(float x, float y, int period, int seed)
	{
		const int ix = int(std::floor(x));
		const int iy = int(std::floor(y));
		const float fx = Smooth(x - float(ix));
		const float fy = Smooth(y - float(iy));
		const auto h = [&](int a, int b) { return Hash(((a % period) + period) % period, ((b % period) + period) % period, seed); };
		return glm::mix(glm::mix(h(ix, iy), h(ix + 1, iy), fx), glm::mix(h(ix, iy + 1), h(ix + 1, iy + 1), fx), fy);
	}

	inline float Fbm(float x, float y, int period, int seed)
	{
		float sum = 0.0f;
		float amp = 0.5f;

		for (int o = 0; o < 4; ++o)
		{
			sum += amp * TileNoise(x, y, period, seed + o * 17);
			x *= 2.0f;
			y *= 2.0f;
			period *= 2;
			amp *= 0.5f;
		}

		return sum / 0.9375f;
	}

	// --- Images -----------------------------------------------------------------------------

	struct Image
	{
		Picture Data;

		Image(std::uint32_t w, std::uint32_t h)
		{
			Data.Width = w;
			Data.Height = h;
			Data.Rgba.assign(std::size_t(w) * h * 4, 255);
		}

		void Set(std::uint32_t x, std::uint32_t y, glm::vec3 c, float a = 1.0f)
		{
			const std::size_t i = (std::size_t(y) * Data.Width + x) * 4;
			Data.Rgba[i + 0] = static_cast<std::uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
			Data.Rgba[i + 1] = static_cast<std::uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
			Data.Rgba[i + 2] = static_cast<std::uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
			Data.Rgba[i + 3] = static_cast<std::uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
		}

		// Metal/roughness in glTF channels.
		void Surface(std::uint32_t x, std::uint32_t y, float roughness, float metal)
		{
			Set(x, y, { 1.0f, roughness, metal });
		}
	};

	inline glm::vec3 Hex(std::uint32_t rgb)
	{
		return glm::vec3(float((rgb >> 16) & 255), float((rgb >> 8) & 255), float(rgb & 255)) / 255.0f;
	}

} // namespace ManCat::Bake
