#include "Tools/Bake/Bake.h"

#include "City/ManCatLook.h"

#include <algorithm>
#include <cmath>

// The sky of the storm, painted once.
namespace ManCat::Bake
{

	namespace
	{

		float SkyHash(int x, int y)
		{
			std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return float((h ^ (h >> 16)) & 0xFFFFFFu) / 16777216.0f;
		}

		float SkyNoise(glm::vec2 p)
		{
			const glm::vec2 i = glm::floor(p);
			glm::vec2 f = p - i;
			f = f * f * (3.0f - 2.0f * f);
			const int x = int(i.x);
			const int y = int(i.y);
			return glm::mix(glm::mix(SkyHash(x, y), SkyHash(x + 1, y), f.x), glm::mix(SkyHash(x, y + 1), SkyHash(x + 1, y + 1), f.x), f.y);
		}

		float SkyFbm(glm::vec2 p, int octaves)
		{
			float sum = 0.0f;
			float amplitude = 0.5f;

			for (int o = 0; o < octaves; ++o)
			{
				sum += amplitude * SkyNoise(p);
				p = glm::vec2(p.x * 1.62f - p.y * 1.18f, p.x * 1.18f + p.y * 1.62f) + 13.7f;
				amplitude *= 0.52f;
			}

			return sum;
		}

		// The storm: torn cloud decks streaming over a huge moon, their edges silver where it
		// shines through, their bellies lit faintly from below by the city. Linear radiance.
		glm::vec3 StormColor(const glm::vec3& d)
		{
			const float up = std::max(d.y, 0.0f);
			const glm::vec2 deck = glm::vec2(d.x, d.z) / (up + 0.16f);
			const glm::vec2 warp(SkyFbm(deck * 0.8f + 3.1f, 4), SkyFbm(deck * 0.8f + 9.7f, 4));
			const float high = SkyFbm(glm::vec2(deck.x * 0.7f, deck.y * 1.5f) + warp * 1.7f, 7);
			const float low = SkyFbm(deck * 1.5f + warp * 1.3f + 31.0f, 7);
			const float cover = glm::smoothstep(0.36f, 0.66f, high * 0.6f + low * 0.42f);
			const float thick = glm::smoothstep(0.42f, 0.8f, low);
			const float angle = std::acos(std::clamp(glm::dot(d, MoonDisc), -1.0f, 1.0f));
			constexpr float Radius = 0.078f;
			const float disc = glm::smoothstep(Radius, Radius - 0.0022f, angle);
			const float glow = std::exp(-angle * 4.2f);
			const float near = std::exp(-angle * 13.0f);

			// The moon's face: grey seas, bright highlands, a little limb darkening.
			const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0, 1, 0), MoonDisc));
			const glm::vec3 top = glm::cross(MoonDisc, right);
			const glm::vec2 face(glm::dot(d, right) / Radius, glm::dot(d, top) / Radius);
			const float seas = glm::smoothstep(0.42f, 0.62f, SkyFbm(face * 1.5f + 5.0f, 6));
			const float craters = SkyFbm(face * 9.0f + 40.0f, 4);
			const float limb = std::sqrt(std::max(1.0f - glm::dot(face, face), 0.0f));
			const glm::vec3 moon = glm::vec3(0.3f, 0.315f, 0.31f) * (0.45f + 0.55f * seas) * (0.75f + 0.4f * craters) * (0.55f + 0.45f * limb);

			const glm::vec3 night = glm::mix(glm::vec3(0.03f, 0.045f, 0.056f), glm::vec3(0.006f, 0.011f, 0.018f), glm::smoothstep(0.0f, 0.5f, up)) + glm::vec3(0.1f, 0.14f, 0.15f) * glow * 0.32f;
			const glm::vec3 belly = glm::mix(glm::vec3(0.044f, 0.055f, 0.062f), glm::vec3(0.012f, 0.018f, 0.025f), glm::smoothstep(0.0f, 0.6f, up));
			const glm::vec3 silver = glm::vec3(0.4f, 0.5f, 0.52f) * (glow * 0.2f + near * 0.4f);
			const float rim = cover * (1.0f - cover) * 4.0f; // The torn edges catch the most.
			const glm::vec3 cloud = belly * (0.65f + 0.8f * low) + silver * (0.25f + 0.85f * rim) * (1.0f - 0.7f * thick);
			glm::vec3 color = glm::mix(night + moon * disc, cloud, cover * (disc > 0.0f ? 0.78f : 0.94f));
			// The haze over the city takes the last few degrees.
			return glm::mix(color, glm::vec3(0.045f, 0.06f, 0.068f) * (1.0f + glow), glm::smoothstep(0.12f, -0.02f, d.y));
		}

		// Six faces side by side: right, left, up, down, ahead and behind.
		Swim::Tooling::Image MakeSky()
		{
			constexpr std::uint32_t Size = 1024;
			Swim::Tooling::Image sky;
			sky.Width = Size * 6;
			sky.Height = Size;
			sky.Rgba.resize(std::size_t(sky.Width) * sky.Height * 4);

			for (int face = 0; face < 6; ++face)
			{
				for (std::uint32_t y = 0; y < Size; ++y)
				{
					for (std::uint32_t x = 0; x < Size; ++x)
					{
						const float s = (float(x) + 0.5f) / float(Size) * 2.0f - 1.0f;
						const float t = 1.0f - (float(y) + 0.5f) / float(Size) * 2.0f;
						// The cube's axes (its +Z is the world's -Z).
						glm::vec3 c;

						switch (face)
						{
						case 0: c = { 1.0f, t, -s }; break;
						case 1: c = { -1.0f, t, s }; break;
						case 2: c = { s, 1.0f, -t }; break;
						case 3: c = { s, -1.0f, t }; break;
						case 4: c = { s, t, 1.0f }; break;
						default: c = { -s, t, -1.0f }; break;
						}

						const glm::vec3 color = StormColor(glm::normalize(glm::vec3(c.x, c.y, -c.z)));
						const std::size_t i = (std::size_t(y) * sky.Width + std::size_t(face) * Size + x) * 4;
						// Half a step of noise: 8 bits would band in a sky this dark.
						const float dither = SkyHash(int(x) + face * 4099, int(y)) - 0.5f;

						for (int k = 0; k < 3; ++k)
						{
							const float l = std::clamp(color[k], 0.0f, 1.0f);
							const float srgb = l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
							sky.Rgba[i + std::size_t(k)] = std::uint8_t(std::clamp(srgb * 255.0f + dither + 0.5f, 0.0f, 255.0f));
						}

						sky.Rgba[i + 3] = 255;
					}
				}
			}

			return sky;
		}

	} // namespace

	void AddSky(Swim::AssetBaker::Baker& baker)
	{
		baker.AddPicture(SkyPicture, MakeSky);
	}

} // namespace ManCat::Bake
