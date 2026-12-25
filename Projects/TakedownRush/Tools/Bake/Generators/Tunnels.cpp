#include "Tools/Bake/Generators/Tunnels.h"

#include "Tools/Bake/Generators/SceneryProps.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace TakedownRush
{

	namespace
	{

		const glm::vec3 Up(0.0f, 1.0f, 0.0f);

		// A box from one point to another, `half` thick (x across, y along the other way).
		void Beam(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, const glm::vec3& across, const glm::vec2& half, int swatch)
		{
			const glm::vec3 way = b - a;
			const float length = glm::length(way);

			if (length > 0.01f)
			{
				m.Box((a + b) * 0.5f, { half.x, length * 0.5f, half.y }, Basis(across, way / length), swatch);
			}
		}

		struct Arch
		{
			std::vector<glm::vec3> Profile;
			const TunnelSection& At;

			// A point of the lining on one side, `off` metres clear of it.
			glm::vec3 Point(std::size_t k, float side, float off) const
			{
				const std::size_t last = Profile.size() - 1;
				const glm::vec2 before(Profile[k > 0 ? k - 1 : 0]);
				const glm::vec2 after(Profile[std::min(k + 1, last)]);
				const glm::vec2 along = k == last ? glm::vec2(1.0f, 0.0f) : glm::normalize(after - before);
				const glm::vec2 p = glm::vec2(Profile[k]) + glm::vec2(along.y, -along.x) * off;
				return At.Position + At.Right * side * (At.HalfWidth + 0.6f - p.x) + Up * p.y;
			}
		};

		// A rib round the arch, standing `off` metres proud of the lining.
		void Rib(FlatMesh& m, const Arch& arch, float off, const glm::vec2& half, int swatch, float shift = 0.0f, bool crown = true)
		{
			const glm::vec3 move = arch.At.Forward * shift;

			for (const float side : { -1.0f, 1.0f })
			{
				if (side < 0.0f ? arch.At.OpenLeft : arch.At.OpenRight)
				{
					continue;
				}

				for (std::size_t k = 0; k + 1 < arch.Profile.size(); ++k)
				{
					Beam(m, arch.Point(k, side, off) + move, arch.Point(k + 1, side, off) + move, arch.At.Forward, half, swatch);
				}
			}

			if (crown)
			{
				Beam(m, arch.Point(arch.Profile.size() - 1, -1.0f, off) + move, arch.Point(arch.Profile.size() - 1, 1.0f, off) + move, arch.At.Forward, half, swatch);
			}
		}

		void Lantern(FlatMesh& m, const glm::vec3& at, float size)
		{
			m.Cylinder(at + Up * size * 0.95f, Up, 0.02f, size * 0.5f, 4, EnvBlackPaint, EnvBlackPaint);
			m.Cylinder(at, Up, size * 0.42f, size * 0.42f, 10, EnvLantern, EnvBlackPaint);
			m.Cylinder(at + Up * size * 0.46f, Up, size * 0.24f, size * 0.06f, 8, EnvBlackPaint, EnvBlackPaint);
			m.Cylinder(at - Up * size * 0.46f, Up, size * 0.24f, size * 0.06f, 8, EnvBlackPaint, EnvBlackPaint);
		}

	} // namespace

	TunnelStyle TunnelStyleFor(Scenery kind)
	{
		switch (kind)
		{
		case Scenery::Harbor:
			return TunnelStyle::Subway;
		case Scenery::Canyon:
		case Scenery::Forest:
			return TunnelStyle::Rock;
		case Scenery::Alpine:
			return TunnelStyle::Ice;
		case Scenery::Eastern:
			return TunnelStyle::Arcade;
		case Scenery::Tropical:
			return TunnelStyle::Aquarium;
		case Scenery::Refinery:
			return TunnelStyle::Steel;
		case Scenery::Italian:
			return TunnelStyle::Brick;
		default:
			return TunnelStyle::Tiled;
		}
	}

	std::vector<glm::vec3> TunnelProfile(float halfWidth)
	{
		constexpr std::array<glm::vec2, 8> Shape{ glm::vec2(0.0f, 0.0f), { 0.0f, 1.1f }, { 0.0f, 3.6f }, { 0.22f, 4.5f }, { 0.75f, 5.4f }, { 1.6f, 6.15f }, { 2.8f, 6.7f }, { 4.3f, TunnelCrown } };
		const float squeeze = std::min(1.0f, halfWidth / 7.5f);
		std::vector<glm::vec3> profile;
		float length = 0.0f;

		for (const glm::vec2& p : Shape)
		{
			const glm::vec2 at(p.x * squeeze, p.y);
			length += profile.empty() ? 0.0f : glm::distance(at, glm::vec2(profile.back()));
			profile.push_back({ at, length });
		}

		for (glm::vec3& p : profile)
		{
			p.z = 1.0f - (1.0f - TunnelHaunch) * p.z / length;
		}

		return profile;
	}

	float TunnelBulge(TunnelStyle style, int sample, int point)
	{
		if ((style != TunnelStyle::Rock && style != TunnelStyle::Ice) || point == 0)
		{
			return 0.0f;
		}

		const float s = static_cast<float>(sample);
		const float k = static_cast<float>(point);
		const float wave = std::sin(s * 1.7f + k * 2.3f) * 0.5f + std::sin(s * 0.63f - k * 1.1f) * 0.8f + std::sin(s * 2.9f + k * 4.1f) * 0.35f;
		return (point == 1 ? 0.05f : 0.2f) * (wave * 0.6f + 0.6f);
	}

	void TunnelFittings(TunnelStyle style, FlatMesh& m, const TunnelSection& at, const TunnelLamp& lamp)
	{
		const Arch arch{ TunnelProfile(at.HalfWidth), at };
		const glm::mat3 r = Basis(at.Right, Up);
		const std::size_t crown = arch.Profile.size() - 1;
		const auto open = [&](float side) { return side < 0.0f ? at.OpenLeft : at.OpenRight; };
		const auto along = [&](float metres) { return at.Forward * metres; };
		// Something as long as the bay along the lining.
		const auto run = [&](std::size_t k, float off, const glm::vec2& half, int swatch, float share)
		{
			for (const float side : { -1.0f, 1.0f })
			{
				if (!open(side))
				{
					const glm::vec3 p = arch.Point(k, side, off);
					Beam(m, p + along(-TunnelBay * 0.5f * share), p + along(TunnelBay * 0.5f * share), Up, half, swatch);
				}
			}
		};
		const auto pipe = [&](std::size_t k, float side, float off, float radius, int swatch)
		{
			if (!open(side))
			{
				m.Cylinder(arch.Point(k, side, off), at.Forward, radius, TunnelBay * 0.5f, 7, swatch, swatch);
			}
		};
		const auto fans = [&](int swatch)
		{
			for (const float side : { -1.0f, 1.0f })
			{
				const glm::vec3 c = at.Position + at.Right * side * at.HalfWidth * 0.32f + Up * (TunnelCrown - 0.8f);
				m.Cylinder(c, at.Forward, 0.55f, 1.5f, 12, swatch, EnvBlackPaint);
				m.Cylinder(c + along(1.52f), at.Forward, 0.42f, 0.02f, 10, EnvBlackPaint, EnvBlackPaint);
				m.Cylinder(c - along(1.52f), at.Forward, 0.42f, 0.02f, 10, EnvBlackPaint, EnvBlackPaint);
				m.Box(c + Up * 0.6f, { 0.06f, 0.2f, 0.9f }, r, EnvMetalDark);
			}
		};
		const auto door = [&]
		{
			const float side = (at.Number / 5) % 2 ? 1.0f : -1.0f;

			if (!open(side))
			{
				const glm::vec3 wall = at.Position + at.Right * side * (at.HalfWidth + 0.52f);
				m.Box(wall + Up * 1.3f, { 0.1f, 1.3f, 0.75f }, r, EnvSignGreen);
				m.Box(wall + Up * 1.3f - at.Right * side * 0.09f, { 0.1f, 1.1f, 0.55f }, r, EnvWhitePaint);
				m.Box(wall + Up * 3.0f - at.Right * side * 0.2f, { 0.3f, 0.22f, 0.7f }, r, EnvSignGreen);
				m.Box(wall + Up * 3.0f - at.Right * side * 0.22f, { 0.3f, 0.08f, 0.45f }, r, EnvSignLight);
			}
		};

		switch (style)
		{
		case TunnelStyle::Tiled:
		case TunnelStyle::Subway:
		{
			run(5, 0.12f, { 0.07f, 0.24f }, style == TunnelStyle::Tiled ? EnvLampHead : EnvNeonCyan, 0.62f);
			run(3, 0.1f, { 0.05f, 0.16f }, EnvMetalDark, 1.0f); // A cable tray.
			run(1, 0.06f, { 0.05f, 0.05f }, EnvMetal, 1.0f);

			if (style == TunnelStyle::Subway)
			{
				Rib(m, arch, 0.12f, { 0.28f, 0.12f }, EnvConcreteDark);
			}

			if (at.Number % 4 == 2)
			{
				fans(style == TunnelStyle::Tiled ? EnvMetal : EnvAccent);
			}

			if (at.Number % 5 == 1)
			{
				door();
			}
			break;
		}
		case TunnelStyle::Rock:
		{
			// Mine timbers, and lamps in cages.
			Rib(m, arch, 0.32f, { 0.2f, 0.18f }, at.Number % 2 ? EnvWoodDark : EnvWood);

			for (const float side : { -1.0f, 1.0f })
			{
				if (!open(side))
				{
					const glm::vec3 p = arch.Point(3, side, 0.55f) + along(TunnelBay * 0.5f);
					m.Box(p, { 0.12f, 0.22f, 0.3f }, r, EnvSodium);
					m.Box(p + Up * 0.27f, { 0.2f, 0.05f, 0.38f }, r, EnvBlackPaint);
					Beam(m, arch.Point(2, side, 0.34f) + along(TunnelBay * 0.5f), arch.Point(2, side, 0.34f) - along(TunnelBay * 0.5f), Up, { 0.1f, 0.06f }, EnvWoodDark);
				}
			}

			pipe(4, 1.0f, 0.5f, 0.07f, EnvBlackPaint);
			break;
		}
		case TunnelStyle::Ice:
		{
			Rib(m, arch, 0.36f, { 0.12f, 0.16f }, EnvMetalDark);
			run(2, 0.4f, { 0.05f, 0.05f }, EnvNeonCyan, 1.0f);

			for (int k = 0; k < 4; ++k) // Icicles.
			{
				const float across = std::sin(static_cast<float>(at.Number * 5 + k) * 2.4f) * at.HalfWidth * 0.5f;
				const float length = 0.5f + 0.5f * std::abs(std::sin(static_cast<float>(at.Number * 3 + k * 7)));
				m.Cone(at.Position + at.Right * across + along(static_cast<float>(k) * 1.8f - 2.6f) + Up * (TunnelCrown + 0.1f), -Up, 0.13f, 0.0f, length, 5, EnvSnow);
			}
			break;
		}
		case TunnelStyle::Brick:
		{
			Rib(m, arch, 0.16f, { 0.45f, 0.16f }, EnvStucco);

			for (const float side : { -1.0f, 1.0f })
			{
				if (!open(side))
				{
					m.Box(arch.Point(2, side, 0.24f), { 0.24f, 0.16f, 0.6f }, r, EnvRock);
					const glm::vec3 p = arch.Point(2, side, 0.5f) + along(TunnelBay * 0.5f) - Up * 0.4f;
					m.Box(p, { 0.16f, 0.26f, 0.16f }, r, EnvWindowWarm);
					m.Cone(p + Up * 0.26f, Up, 0.26f, 0.03f, 0.22f, 6, EnvBlackPaint);
					m.Box(p + at.Right * side * 0.25f - Up * 0.3f, { 0.25f, 0.04f, 0.04f }, r, EnvBlackPaint);
				}
			}
			break;
		}
		case TunnelStyle::Steel:
		{
			Rib(m, arch, 0.2f, { 0.1f, 0.2f }, EnvRustDark, 0.12f);
			Rib(m, arch, 0.36f, { 0.22f, 0.04f }, EnvChevronYellow, 0.12f);
			pipe(4, -1.0f, 0.75f, 0.28f, EnvRust);
			pipe(5, -1.0f, 0.8f, 0.2f, EnvContainer1);
			pipe(4, 1.0f, 0.75f, 0.34f, EnvMetal);
			pipe(2, 1.0f, 0.4f, 0.14f, EnvRedPaint);
			run(6, 0.3f, { 0.08f, 0.2f }, EnvSodium, 0.35f);

			if (at.Number % 2)
			{
				for (const float side : { -1.0f, 1.0f })
				{
					if (!open(side))
					{
						m.Cylinder(arch.Point(2, side, 0.45f), Up, 0.16f, 0.2f, 8, EnvBeacon, EnvBlackPaint);
					}
				}
			}
			else if (at.Number % 4 == 2)
			{
				fans(EnvRust);
			}
			break;
		}
		case TunnelStyle::Aquarium:
		{
			Rib(m, arch, 0.14f, { 0.2f, 0.16f }, EnvWhitePaint);
			Rib(m, arch, 0.1f, { 0.09f, 0.1f }, EnvWhitePaint, TunnelBay * 0.5f);
			run(1, 0.16f, { 0.12f, 0.16f }, EnvWhitePaint, 1.0f);
			run(1, 0.3f, { 0.04f, 0.04f }, EnvNeonCyan, 1.0f);
			run(6, 0.1f, { 0.05f, 0.1f }, at.Number % 2 ? EnvNeonPink : EnvNeonCyan, 1.0f);
			break;
		}
		case TunnelStyle::Arcade:
		{
			Rib(m, arch, 0.2f, { 0.22f, 0.2f }, EnvRedPaint);
			run(2, 0.2f, { 0.12f, 0.16f }, EnvRedPaint, 1.0f);
			run(1, 0.12f, { 0.1f, 0.1f }, EnvBlackPaint, 1.0f);

			for (int k = -1; k <= 1; ++k)
			{
				Lantern(m, at.Position + at.Right * static_cast<float>(k) * at.HalfWidth * 0.42f + along(at.Number % 2 ? 2.0f : -2.0f) + Up * (TunnelCrown - 1.1f), k == 0 ? 1.1f : 0.8f);
			}
			break;
		}
		}

		// Real light on the road and the cars, every other bay; the lining has its own (its texture).
		if (at.Number % 2 == 0)
		{
			static constexpr glm::vec3 Colors[] = { { 1.0f, 0.86f, 0.66f }, { 0.55f, 0.95f, 1.0f }, { 1.0f, 0.62f, 0.3f }, { 0.55f, 0.8f, 1.0f }, { 1.0f, 0.72f, 0.42f }, { 1.0f, 0.58f, 0.26f }, { 0.4f, 0.85f, 1.0f },
				{ 1.0f, 0.42f, 0.24f } };
			lamp(at.Position + Up * (arch.Profile[crown].y - 0.9f), Colors[static_cast<std::size_t>(style)], 900.0f, 24.0f);
		}
	}

	void TunnelMouth(TunnelStyle style, FlatMesh& m, const TunnelSection& at, const std::string& name, const TunnelLamp& lamp)
	{
		const Arch arch{ TunnelProfile(at.HalfWidth), at };
		const glm::mat3 r = Basis(at.Right, Up);
		const glm::vec3 front = -at.Forward * 1.85f;
		static constexpr int Trim[] = { EnvLampHead, EnvNeonCyan, EnvWoodDark, EnvNeonCyan, EnvStucco, EnvChevronYellow, EnvNeonPink, EnvRedPaint };
		const int trim = Trim[static_cast<std::size_t>(style)];
		const bool heavy = style == TunnelStyle::Rock || style == TunnelStyle::Brick || style == TunnelStyle::Steel || style == TunnelStyle::Arcade;
		const glm::vec2 thick = heavy ? glm::vec2(0.35f, 0.3f) : glm::vec2(0.09f, 0.12f);
		Arch frame = arch;

		for (std::size_t k = 0; k + 1 < frame.Profile.size(); ++k)
		{
			for (const float side : { -1.0f, 1.0f })
			{
				Beam(m, frame.Point(k, side, -0.15f) + front, frame.Point(k + 1, side, -0.15f) + front, at.Forward, thick, trim);
			}
		}

		Beam(m, frame.Point(frame.Profile.size() - 1, -1.0f, -0.15f) + front, frame.Point(frame.Profile.size() - 1, 1.0f, -0.15f) + front, at.Forward, thick, trim);

		// Yellow and black on the jambs: here the wall starts.
		for (const float side : { -1.0f, 1.0f })
		{
			for (int k = 0; k < 6; ++k)
			{
				m.Box(at.Position + front + at.Right * side * (at.HalfWidth + 1.5f) + Up * (0.25f + 0.5f * static_cast<float>(k)), { 0.55f, 0.25f, 0.1f }, r, k % 2 ? EnvBlackPaint : EnvChevronYellow);
			}
		}

		if (!name.empty())
		{
			const glm::vec3 middle = at.Position + front + Up * (TunnelCrown + 1.35f);
			const float half = std::min(at.HalfWidth * 0.8f, 0.72f * static_cast<float>(name.size()));
			m.Box(middle, { half + 0.5f, 0.95f, 0.14f }, r, EnvBlackPaint);

			for (const float y : { -0.95f, 0.95f })
			{
				m.Box(middle + Up * y - at.Forward * 0.05f, { half + 0.55f, 0.07f, 0.16f }, r, heavy ? EnvSodium : EnvNeonPink);
			}

			LampText(m, name, middle - at.Forward * 0.2f, at.Right, Up, half * 2.0f, 1.4f, EnvNeonYellow);
		}

		lamp(at.Position + Up * (TunnelCrown - 1.0f) + at.Forward * 4.0f, { 1.0f, 0.75f, 0.5f }, 700.0f, 20.0f);
	}

} // namespace TakedownRush
