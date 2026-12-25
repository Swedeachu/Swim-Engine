#include "Art/StadiumShape.h"

#include <cmath>
#include <utility>

namespace SuperStrikers
{

	Dressing& GroundDressing()
	{
		static Dressing dressing;
		return dressing;
	}

	bool StadiumIndoors(int stadium)
	{
		const auto id = static_cast<StadiumId>(stadium);
		return id == StadiumId::Foundry || id == StadiumId::Colosseum;
	}

	float StadiumRoof(int stadium, const Pitch& pitch, float x, float z)
	{
		constexpr float Open = -1.0e9f;

		switch (static_cast<StadiumId>(stadium))
		{
		case StadiumId::Foundry: return std::abs(z) < 3.2f && std::abs(x) < pitch.HalfLength + 10.0f ? Open : 26.0f; // The ridge vent.
		case StadiumId::Colosseum: return std::abs(x) < pitch.HalfLength * 0.92f && std::abs(z) < pitch.HalfWidth * 0.92f ? Open : 27.0f;
		default: return Open;
		}
	}

	std::vector<Flood> StadiumFloods(int stadium, const Pitch& pitch)
	{
		std::vector<Flood> floods;
		constexpr glm::vec3 Rim(0.66f, 0.84f, 1.0f);
		const float x = pitch.HalfLength;
		const float z = pitch.HalfWidth;
		const auto add = [&](const glm::vec3& at, const glm::vec3& target, const glm::vec3& color, float lux, const glm::vec2& panel)
		{
			Flood flood;
			flood.Position = at;
			flood.Target = target;
			flood.Color = color;
			flood.Lux = lux;
			// Wide enough for its half of the pitch and the front rows.
			flood.Cone = std::clamp(std::atan((x * 0.72f + 5.0f) / glm::length(at - target)) + 0.12f, 0.4f, 1.1f);
			flood.Panel = panel;
			// The two over the camera's shoulders draw the players' shadows. The others only fill:
			// every shadowed lamp is the whole ground drawn once more.
			flood.Shadows = at.z > 0.0f && std::abs(at.x) > 1.0f;
			floods.push_back(flood);
		};

		switch (static_cast<StadiumId>(stadium))
		{
		case StadiumId::Scrapyard:
		case StadiumId::Docks:
		case StadiumId::Rooftop:
		{
			const bool docks = static_cast<StadiumId>(stadium) == StadiumId::Docks;
			const bool roof = static_cast<StadiumId>(stadium) == StadiumId::Rooftop;
			const float high = docks ? 24.0f : roof ? 17.0f : 20.0f;
			const float out = roof ? 9.0f : 11.0f;
			const glm::vec3 color = docks ? glm::vec3(1.0f, 0.9f, 0.74f) : roof ? glm::vec3(0.86f, 0.93f, 1.0f) : glm::vec3(1.0f, 0.93f, 0.8f);

			for (const float sx : { -1.0f, 1.0f })
			{
				for (const float sz : { -1.0f, 1.0f })
				{
					// From the front they light the pitch, a third more than the stands get. From the
					// far side comes a colder edge down everybody's shoulders.
					add({ sx * (x + out), high + x * 0.12f, sz * (z + (sz > 0.0f ? 9.0f : 12.0f)) }, { sx * x * 0.34f, 0.0f, sz * z * 0.12f }, sz > 0.0f ? color : color * Rim, sz > 0.0f ? 4.6f : 3.4f, { 2.1f, 1.3f });
				}
			}

			break;
		}
		case StadiumId::Foundry:
			for (const float sx : { -1.0f, 1.0f })
			{
				for (const float sz : { -1.0f, 1.0f })
				{
					add({ sx * x * 0.55f, 22.5f, sz * (z * 0.5f + 5.0f) }, { sx * x * 0.45f, 0.0f, sz * z * 0.2f }, sz > 0.0f ? glm::vec3(1.0f, 0.84f, 0.64f) : Rim, sz > 0.0f ? 3.8f : 3.0f, { 1.3f, 0.9f });
				}
			}

			break;
		case StadiumId::Colosseum:
			for (const float sx : { -1.0f, 0.0f, 1.0f })
			{
				for (const float sz : { -1.0f, 1.0f })
				{
					add({ sx * x * 0.9f, 25.0f, sz * (z + 3.0f) }, { sx * x * 0.6f, 0.0f, sz * z * 0.15f }, sz > 0.0f ? glm::vec3(0.94f, 0.96f, 1.0f) : Rim, sz > 0.0f ? 3.0f : 2.3f, { 1.7f, 0.9f });
				}
			}

			break;
		}

		return floods;
	}

} // namespace SuperStrikers

namespace SuperStrikers::Grounds
{

	// --- Noise ------------------------------------------------------------------------------

	namespace
	{
		std::uint32_t Scramble(std::uint32_t x)
		{
			x ^= x >> 16;
			x *= 0x7feb352du;
			x ^= x >> 15;
			x *= 0x846ca68bu;
			x ^= x >> 16;
			return x;
		}

		float Fade(float t) { return t * t * (3.0f - 2.0f * t); }
	} // namespace

	float Hash(int x, int y, std::uint32_t seed)
	{
		return static_cast<float>(Scramble(static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^ seed * 83492791u) & 0xffffffu) / 16777215.0f;
	}

	float Noise(float x, float y, std::uint32_t seed)
	{
		const float fx = std::floor(x);
		const float fy = std::floor(y);
		const int ix = static_cast<int>(fx);
		const int iy = static_cast<int>(fy);
		const float sx = Fade(x - fx);
		const float sy = Fade(y - fy);
		return glm::mix(glm::mix(Hash(ix, iy, seed), Hash(ix + 1, iy, seed), sx), glm::mix(Hash(ix, iy + 1, seed), Hash(ix + 1, iy + 1, seed), sx), sy);
	}

	float Fbm(float x, float y, int octaves, std::uint32_t seed)
	{
		float value = 0.0f;
		float amplitude = 0.5f;
		float total = 0.0f;

		for (int o = 0; o < octaves; ++o)
		{
			value += amplitude * Noise(x, y, seed + static_cast<std::uint32_t>(o) * 101u);
			total += amplitude;
			amplitude *= 0.5f;
			x = x * 2.03f + 7.1f;
			y = y * 2.03f + 3.7f;
		}

		return value / total;
	}

	glm::vec3 Linear(const glm::vec3& srgb) { return glm::pow(glm::max(srgb, glm::vec3(0.0f)), glm::vec3(2.2f)); }

	Colours ColoursOf(int team, int against)
	{
		const TeamInfo& info = GetTeam(team);
		Colours colours{ info.Primary, info.Secondary, info.Accent };

		if (against >= 0 && glm::length(info.Primary - GetTeam(against).Primary) < 0.32f)
		{
			std::swap(colours.Main, colours.Second);
		}

		return colours;
	}

} // namespace SuperStrikers::Grounds
