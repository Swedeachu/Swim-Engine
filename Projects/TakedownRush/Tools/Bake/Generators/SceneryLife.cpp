#include "Tools/Bake/Generators/SceneryLife.h"

#include "Tools/Bake/Generators/SceneryTextures.h"
#include "Engine/Math/Dice.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace TakedownRush
{

	namespace
	{

		const glm::vec3 Up(0.0f, 1.0f, 0.0f);

		glm::mat3 RotY(float yaw)
		{
			const float c = std::cos(yaw);
			const float s = std::sin(yaw);
			return { { c, 0.0f, -s }, { 0.0f, 1.0f, 0.0f }, { s, 0.0f, c } };
		}

		void Beam(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, float radius, int swatch, int sides = 6)
		{
			const glm::vec3 d = b - a;

			if (glm::length(d) > 1e-3f)
			{
				m.Cylinder((a + b) * 0.5f, glm::normalize(d), radius, glm::length(d) * 0.5f, sides, swatch, swatch);
			}
		}

		// Birds with their wings at all heights, wheeling together. Front -Z.
		FlatMesh Flock(int swatch, std::uint32_t seed)
		{
			FlatMesh m;
			Engine::Dice dice{ seed };

			for (int k = 0; k < 13; ++k)
			{
				const glm::vec3 at(dice.Range(-9.0f, 9.0f), dice.Range(-2.5f, 2.5f), dice.Range(-8.0f, 8.0f));
				const float lift = dice.Range(-0.18f, 0.34f);
				const float span = dice.Range(0.6f, 0.85f);

				for (const float side : { -1.0f, 1.0f })
				{
					const glm::vec3 root = at;
					const glm::vec3 elbow = at + glm::vec3(side * span * 0.5f, lift * 0.8f, -0.06f);
					const glm::vec3 tip = at + glm::vec3(side * span, lift * 0.5f, 0.2f);
					const glm::vec3 chord(0, 0, 0.24f);

					for (const glm::vec3& face : { Up, -Up })
					{
						m.Quad(root - chord * 0.5f, elbow - chord * 0.5f, elbow + chord * 0.5f, root + chord * 0.5f, swatch, &face);
						m.Tri(elbow - chord * 0.5f, tip, elbow + chord * 0.5f, swatch, &face);
					}
				}

				m.Box(at, { 0.06f, 0.06f, 0.32f }, glm::mat3(1.0f), swatch);
			}

			return m;
		}

		// A small plane pulling letters. Front -Z.
		FlatMesh BannerPlane(const std::string& text)
		{
			FlatMesh m;
			const glm::mat3 one(1.0f);
			std::vector<std::vector<glm::vec3>> body;

			for (const glm::vec2& p : { glm::vec2(0.35f, -3.6f), glm::vec2(0.6f, -3.3f), glm::vec2(0.75f, -2.4f), glm::vec2(0.75f, 0.4f), glm::vec2(0.2f, 3.5f) })
			{
				std::vector<glm::vec3> ring;

				for (int k = 0; k < 14; ++k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / 14.0f;
					ring.push_back({ std::cos(a) * p.x, std::sin(a) * p.x, p.y });
				}

				body.push_back(std::move(ring));
			}

			m.Loft(body, EnvRedPaint, true, true);
			m.Box({ 0, 0.95f, -0.9f }, { 5.4f, 0.09f, 0.75f }, one, EnvWhitePaint);
			m.Box({ 0, 0.62f, -1.1f }, { 0.55f, 0.4f, 1.0f }, one, EnvGlassDark);
			m.Box({ 0, 0.25f, 3.1f }, { 1.7f, 0.06f, 0.45f }, one, EnvWhitePaint);
			m.Box({ 0, 0.95f, 3.15f }, { 0.06f, 0.8f, 0.45f }, one, EnvRedPaint);
			m.Cylinder({ 0, 0, -3.7f }, { 0, 0, 1 }, 1.15f, 0.02f, 20, EnvGlassDark, EnvGlassDark);
			Beam(m, { -0.8f, -1.2f, -1.6f }, { 0.8f, -1.2f, -1.6f }, 0.24f, EnvTire, 10);
			const float half = 0.95f * static_cast<float>(text.size());
			const float start = 16.0f;
			Beam(m, { 0, 0, 3.4f }, { 0, 0, start }, 0.02f, EnvBlackPaint, 4);
			m.Box({ 0, 0, start + half }, { 0.03f, 1.6f, half + 0.6f }, one, EnvWhitePaint);

			for (const float side : { -1.0f, 1.0f })
			{
				LampText(m, text, { side * 0.09f, 0, start + half }, { 0, 0, -side }, Up, half * 2.0f, 2.1f, EnvContainer0);
			}

			return m;
		}

		// People along the edge of a roof, a banner under them.
		void RoofParty(PropSink& sink, const RoofSpot& roof, Engine::Dice& dice)
		{
			const glm::vec3 edge = roof.Top + roof.Out * (roof.HalfDepth - 0.75f) + Up * 0.35f;
			const float half = std::min(roof.HalfWidth - 0.8f, 8.0f);
			const float width = 4.4f;
			const int groups = std::max(1, static_cast<int>(half * 2.0f / width));

			for (int k = 0; k < groups; ++k)
			{
				const SignRect cell = CrowdCell(dice.Pick(CrowdStrips));
				const glm::vec3 mid = edge + roof.Along * (width * (static_cast<float>(k) - 0.5f * static_cast<float>(groups - 1)));
				const glm::vec3 a = mid - roof.Along * width * 0.5f;
				const glm::vec3 b = mid + roof.Along * width * 0.5f;
				sink.Crowd(roof.Top).Quad(a, b, b + Up * CrowdHeight, a + Up * CrowdHeight, { cell.Min.x, cell.Max.y }, cell.Max, { cell.Max.x, cell.Min.y }, cell.Min, roof.Out);
			}

			FlatMesh& m = sink.Flat(roof.Top);
			const glm::mat3 frame(roof.Along, Up, glm::cross(roof.Along, Up));
			// Flags on poles behind them, and a painted sheet over the parapet.
			constexpr int colors[] = { EnvRedPaint, EnvChevronYellow, EnvContainer1, EnvWhitePaint };
			m.Box(roof.Top + roof.Out * (roof.HalfDepth + 0.45f) - Up * 0.75f, { half * 0.7f, 0.75f, 0.03f }, frame, colors[dice.Pick(3)]);
			LampText(m, dice.Chance(0.5f) ? "GO GO GO" : "TAKE THEM DOWN", roof.Top + roof.Out * (roof.HalfDepth + 0.52f) - Up * 0.75f, glm::cross(Up, roof.Out), Up, half * 1.25f, 0.85f, EnvBlackPaint);

			for (const float x : { -0.9f, 0.0f, 0.9f })
			{
				const glm::vec3 foot = edge - roof.Out * 1.6f + roof.Along * (half * x);
				Beam(m, foot, foot + Up * 4.4f, 0.05f, EnvMetal);
				m.Box(foot + Up * 3.8f + roof.Along * 0.95f, { 0.95f, 0.55f, 0.03f }, frame, colors[dice.Pick(4)]);
			}
		}

		// A jib crane on the roof, slewing over the street.
		void RoofCrane(PropSink& sink, const RoofSpot& roof, Engine::Dice& dice)
		{
			constexpr float Mast = 17.0f;
			FlatMesh& m = sink.Flat(roof.Top);

			for (const float x : { -0.8f, 0.8f })
			{
				for (const float z : { -0.8f, 0.8f })
				{
					Beam(m, roof.Top + glm::vec3(x, 0, z), roof.Top + glm::vec3(x, Mast, z), 0.1f, EnvCraneYellow);
				}
			}

			for (int k = 0; k < 9; ++k)
			{
				const float y0 = static_cast<float>(k) * Mast / 9.0f;
				const float y1 = static_cast<float>(k + 1) * Mast / 9.0f;
				const float flip = k % 2 ? 1.0f : -1.0f;
				Beam(m, roof.Top + glm::vec3(-0.8f * flip, y0, 0.8f), roof.Top + glm::vec3(0.8f * flip, y1, 0.8f), 0.05f, EnvCraneYellow, 4);
				Beam(m, roof.Top + glm::vec3(-0.8f * flip, y0, -0.8f), roof.Top + glm::vec3(0.8f * flip, y1, -0.8f), 0.05f, EnvCraneYellow, 4);
			}

			SceneryMover jib;
			jib.Name = "Crane jib";
			jib.At = roof.Top + Up * Mast;
			jib.Yaw = dice.Range(0.0f, 6.0f);
			jib.Spin = dice.Chance(0.5f) ? 0.09f : -0.07f;
			FlatMesh& j = jib.Mesh;
			const glm::mat3 one(1.0f);
			j.Box({ 0, 0.7f, 0 }, { 1.2f, 0.7f, 1.2f }, one, EnvWhitePaint);
			j.Box({ 0, 0.9f, -1.25f }, { 0.9f, 0.4f, 0.05f }, one, EnvGlassDark);

			for (const float x : { -0.6f, 0.6f })
			{
				Beam(j, { x, 1.4f, 9.0f }, { x, 1.4f, -28.0f }, 0.09f, EnvCraneYellow);
			}

			Beam(j, { 0, 2.6f, 7.0f }, { 0, 2.6f, -26.0f }, 0.09f, EnvCraneYellow);

			for (int k = 0; k < 17; ++k)
			{
				const float z = 7.0f - 2.0f * static_cast<float>(k);

				for (const float x : { -0.6f, 0.6f })
				{
					Beam(j, { x, 1.4f, z }, { 0, 2.6f, z - 1.0f }, 0.045f, EnvCraneYellow, 4);
					Beam(j, { 0, 2.6f, z - 1.0f }, { x, 1.4f, z - 2.0f }, 0.045f, EnvCraneYellow, 4);
				}
			}

			Beam(j, { 0, 1.4f, 0 }, { 0, 6.0f, 0 }, 0.16f, EnvCraneYellow);
			Beam(j, { 0, 6.0f, 0 }, { 0, 2.7f, -20.0f }, 0.04f, EnvBlackPaint, 4);
			Beam(j, { 0, 6.0f, 0 }, { 0, 1.6f, 8.0f }, 0.04f, EnvBlackPaint, 4);
			j.Box({ 0, 0.4f, 8.0f }, { 1.0f, 1.1f, 1.0f }, one, EnvConcrete);
			Beam(j, { 0, 1.4f, -21.0f }, { 0, -8.0f, -21.0f }, 0.03f, EnvBlackPaint, 4);
			j.Box({ 0, -8.6f, -21.0f }, { 1.6f, 0.18f, 0.5f }, one, EnvRust);
			j.Box({ 0, 6.2f, 0 }, glm::vec3(0.18f), one, EnvBeacon);
			j.Box({ 0, 1.8f, -28.0f }, glm::vec3(0.16f), one, EnvBeacon);
			sink.Move(std::move(jib));
		}

		// Two people in a cradle going up and down the front of a tower.
		void WindowCleaners(PropSink& sink, const RoofSpot& roof)
		{
			SceneryMover cradle;
			cradle.Name = "Window cleaners";
			cradle.Upright = true;
			cradle.Closed = true;
			cradle.Speed = 1.1f;
			const glm::vec3 at = roof.Top + roof.Out * (roof.HalfDepth + 1.0f);
			cradle.Yaw = std::atan2(-roof.Out.x, -roof.Out.z);
			const float low = std::max(roof.Height * 0.25f, 9.0f);
			const float drop = roof.Height - low;
			cradle.Path = { at - Up * 3.0f, at - Up * (drop * 0.5f), at - Up * drop, at - Up * (drop * 0.5f) };
			const glm::mat3 one(1.0f);
			FlatMesh& m = cradle.Mesh;
			m.Box({ 0, 0.05f, 0 }, { 2.4f, 0.06f, 0.5f }, one, EnvMetalDark);

			for (const float z : { -0.5f, 0.5f })
			{
				m.Box({ 0, 1.05f, z }, { 2.4f, 0.05f, 0.04f }, one, EnvCraneYellow);
				m.Box({ 0, 0.55f, z }, { 2.4f, 0.04f, 0.03f }, one, EnvCraneYellow);
			}

			for (const float x : { -2.35f, 2.35f })
			{
				Beam(m, { x, 0.05f, 0 }, { x, 11.0f, 0 }, 0.025f, EnvBlackPaint, 4);
			}

			for (const float x : { -1.0f, 0.9f })
			{
				m.Box({ x, 0.5f, 0 }, { 0.16f, 0.42f, 0.13f }, one, EnvContainer1);
				m.Box({ x, 1.2f, 0 }, { 0.22f, 0.32f, 0.15f }, one, EnvChevronYellow);
				m.Box({ x, 1.68f, 0 }, { 0.12f, 0.15f, 0.13f }, one, EnvStucco);
				m.Cone({ x, 1.78f, 0 }, Up, 0.17f, 0.08f, 0.14f, 10, EnvWhitePaint);
				Beam(m, { x + 0.2f, 1.35f, 0 }, { x + 0.45f, 1.75f, 0.45f }, 0.06f, EnvChevronYellow);
			}

			sink.Move(std::move(cradle));
		}

		// Something that turns on top of a building: a lit cube, a radar or a giant doughnut.
		void RoofSpinner(PropSink& sink, const RoofSpot& roof, bool night, Engine::Dice& dice)
		{
			const int kind = dice.Pick(3);
			const glm::vec3 foot = roof.Top + roof.Out * (roof.HalfDepth * 0.4f);
			Beam(sink.Flat(roof.Top), foot, foot + Up * 3.4f, 0.22f, EnvMetalDark, 8);
			SceneryMover what;
			what.Name = "Roof sign";
			what.At = foot + Up * 3.4f;
			what.Spin = kind == 1 ? 1.6f : 0.55f;
			FlatMesh& m = what.Mesh;
			const glm::mat3 one(1.0f);

			if (kind == 0)
			{
				const char* words[] = { "FIZZ", "NITRO", "TURBO" };
				const std::string word = words[dice.Pick(3)];
				m.Box({ 0, 2.0f, 0 }, { 2.6f, 1.6f, 2.6f }, one, EnvBlackPaint);

				for (int k = 0; k < 4; ++k)
				{
					const glm::mat3 r = RotY(static_cast<float>(k) * glm::half_pi<float>());
					LampText(m, word, r * glm::vec3(0, 2.0f, 2.72f), r * glm::vec3(1, 0, 0), Up, 4.4f, 1.6f, night ? EnvNeonPink + k % 3 : EnvChevronYellow);
				}
			}
			else if (kind == 1)
			{
				// A radar.
				for (int k = -5; k <= 5; ++k)
				{
					const float x = static_cast<float>(k) * 0.42f;
					m.Box({ x, 0.9f, -0.35f + 0.035f * x * x }, { 0.19f, 0.7f, 0.03f }, one, EnvWhitePaint);
				}

				Beam(m, { 0, 0, 0 }, { 0, 0.9f, 0.5f }, 0.07f, EnvMetalDark);
				Beam(m, { 0, 0.9f, 0.9f }, { 0, 0.9f, -0.3f }, 0.05f, EnvMetalDark);
			}
			else
			{
				// The doughnut.
				constexpr int Around = 28;
				constexpr int Tube = 12;
				const auto at = [](int i, int j, float grow)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(i) / Around;
					const float b = glm::two_pi<float>() * static_cast<float>(j) / Tube;
					const float r = 1.9f + (0.85f + grow) * std::cos(b);
					return glm::vec3(std::cos(a) * r, 2.9f + std::sin(a) * r, (0.85f + grow) * std::sin(b));
				};

				for (int i = 0; i < Around; ++i)
				{
					const float a = glm::two_pi<float>() * (static_cast<float>(i) + 0.5f) / Around;
					const glm::vec3 ring(std::cos(a) * 1.9f, 2.9f + std::sin(a) * 1.9f, 0);

					for (int j = 0; j < Tube; ++j)
					{
						const bool icing = j >= 1 && j < 5;
						const float grow = icing ? 0.07f : 0.0f;
						const glm::vec3 p0 = at(i, j, grow);
						const glm::vec3 p2 = at(i + 1, j + 1, grow);
						const glm::vec3 out = (p0 + p2) * 0.5f - ring;
						m.Quad(p0, at(i + 1, j, grow), p2, at(i, j + 1, grow), icing ? EnvBlossom : EnvSand, &out);
					}
				}
			}

			sink.Move(std::move(what));
		}

		// A ball of dry twigs.
		FlatMesh Tumbleweed(std::uint32_t seed)
		{
			FlatMesh m;
			Engine::Dice dice{ seed };

			for (int k = 0; k < 40; ++k)
			{
				const float a = dice.Range(0.0f, 6.28f);
				const float h = dice.Range(-0.95f, 0.95f);
				const float r = std::sqrt(1.0f - h * h) * 0.7f;
				const glm::vec3 p(std::cos(a) * r, h * 0.7f, std::sin(a) * r);
				const float b = a + dice.Range(0.6f, 1.5f);
				const float h2 = std::clamp(h + dice.Range(-0.5f, 0.5f), -0.95f, 0.95f);
				const float r2 = std::sqrt(1.0f - h2 * h2) * 0.7f;
				Beam(m, p, { std::cos(b) * r2, h2 * 0.7f, std::sin(b) * r2 }, 0.018f, k % 3 ? EnvThatch : EnvWoodDark, 3);
			}

			return m;
		}

	} // namespace

	int BuildLife(const Track& track, PropSink& sink, std::uint32_t seed)
	{
		Engine::Dice dice{ seed | 1u };
		const TrackTheme& theme = track.GetTheme();
		const Scenery kind = theme.Kind;
		const auto& main = track.Main().Samples;
		const int n = static_cast<int>(main.size());
		int made = 0;
		const auto at = [&](float share) -> const TrackSample& { return main[static_cast<std::size_t>(static_cast<int>(share * static_cast<float>(n)) % n)]; };

		// What stands on the buildings by the road.
		int cranes = 0;
		int cradles = 0;
		int spinners = 0;
		int parties = 0;

		for (const RoofSpot& roof : sink.Roofs)
		{
			if (!roof.Front)
			{
				if (roof.Height > 34.0f && cranes < 4 && roof.HalfWidth > 6.0f && dice.Chance(0.07f) && (kind == Scenery::City || kind == Scenery::Freeway || kind == Scenery::Harbor))
				{
					RoofCrane(sink, roof, dice);
					++cranes;
				}

				continue;
			}

			if (roof.Height < 19.0f && roof.HalfWidth > 4.5f && parties < 14 && dice.Chance(0.3f))
			{
				RoofParty(sink, roof, dice);
				++parties;
			}
			else if (roof.Height > 24.0f && !roof.Stepped && cradles < 5 && dice.Chance(0.22f) && !theme.Night)
			{
				WindowCleaners(sink, roof);
				++cradles;
			}
			else if (roof.Height < 60.0f && spinners < 9 && dice.Chance(0.18f))
			{
				RoofSpinner(sink, roof, theme.Night, dice);
				++spinners;
			}
		}

		made += cranes + cradles + spinners + parties;

		// Birds wheel over the road.
		const int flocks = theme.Night ? 2 : 5;

		for (int k = 0; k < flocks; ++k)
		{
			const TrackSample& s = at((static_cast<float>(k) + 0.4f) / static_cast<float>(flocks));
			const glm::vec3 centre = s.Position + s.Right * dice.Range(-50.0f, 50.0f) + Up * dice.Range(24.0f, 40.0f);
			SceneryMover birds;
			birds.Name = "Birds";
			birds.Closed = true;
			birds.Speed = dice.Range(9.0f, 13.0f);
			birds.Bob = 1.6f;
			birds.Mesh = Flock(kind == Scenery::Harbor || kind == Scenery::Tropical || kind == Scenery::Alpine ? EnvWhitePaint : EnvBlackPaint, seed + static_cast<std::uint32_t>(k) * 97u + 3u);
			const float reach = dice.Range(45.0f, 80.0f);

			for (int p = 0; p < 6; ++p)
			{
				const float a = static_cast<float>(p) * glm::two_pi<float>() / 6.0f;
				birds.Path.push_back(centre + glm::vec3(std::cos(a) * reach, p % 2 ? 5.0f : -3.0f, std::sin(a) * reach * 0.7f));
			}

			sink.Move(std::move(birds));
			++made;
		}

		// A plane tows its banner round the course, over the start too.
		if (!theme.Night && kind != Scenery::Alpine)
		{
			SceneryMover plane;
			plane.Name = "Banner plane";
			plane.Closed = true;
			plane.Upright = true;
			plane.Speed = 24.0f;
			plane.Bob = 0.7f;
			plane.Mesh = BannerPlane(kind == Scenery::Canyon ? "RED ROCK 500" : kind == Scenery::Tropical ? "SURF AND TURF" : "TAKEDOWN RUSH");

			for (int p = 0; p < 7; ++p)
			{
				const TrackSample& s = at(static_cast<float>(p) / 7.0f);
				plane.Path.push_back(s.Position + s.Right * (p % 2 ? 30.0f : -25.0f) + Up * (kind == Scenery::City ? 78.0f : 52.0f));
			}

			sink.Move(std::move(plane));
			++made;
		}

		// Paper lanterns let go from the squares.
		if (kind == Scenery::Eastern)
		{
			for (int k = 0; k < 6; ++k)
			{
				const TrackSample& s = at((static_cast<float>(k) + 0.25f) / 6.0f);
				const glm::vec3 foot = s.Position + s.Right * ((k % 2 ? 1.0f : -1.0f) * (s.HalfWidth + 9.0f)) + Up * 3.0f;
				SceneryMover lantern;
				lantern.Name = "Paper lanterns";
				lantern.Upright = true;
				lantern.Speed = 1.9f;
				lantern.Count = 7;
				lantern.Gap = 8.5f;
				lantern.Bob = 0.3f;
				lantern.Mesh.Lathe({ { 0.0f, 0.0f }, { 0.34f, 0.0f }, { 0.52f, 0.5f }, { 0.5f, 1.0f }, { 0.0f, 1.25f } }, 12, EnvLantern, glm::vec3(0.0f));
				glm::vec3 p = foot;

				for (int i = 0; i < 6; ++i)
				{
					lantern.Path.push_back(p);
					p += glm::vec3(dice.Range(-6.0f, 6.0f), 12.0f, dice.Range(-6.0f, 6.0f));
				}

				sink.Move(std::move(lantern));
				++made;
			}
		}

		// Tumbleweed beside the desert road.
		if (kind == Scenery::Canyon || kind == Scenery::Refinery)
		{
			for (int k = 0; k < 10; ++k)
			{
				const int from = static_cast<int>((static_cast<float>(k) + 0.3f) / 10.0f * static_cast<float>(n));
				const float side = k % 2 ? 1.0f : -1.0f;
				SceneryMover weed;
				weed.Name = "Tumbleweed";
				weed.Speed = dice.Range(4.5f, 7.0f);
				weed.Lift = 0.75f;
				weed.Axis = { 1, 0, 0 };
				weed.Spin = -weed.Speed / 0.7f;
				weed.Mesh = Tumbleweed(seed + 31u * static_cast<std::uint32_t>(k + 1));
				bool open = true;

				for (int i = 0; i < 8; ++i)
				{
					const TrackSample& s = main[static_cast<std::size_t>((from + i * 7) % n)];
					glm::vec3 p = s.Position + s.Right * side * (s.HalfWidth + 7.0f + 2.5f * std::sin(static_cast<float>(i) * 1.3f));
					p.y = sink.Ground(p.x, p.z);
					open = open && sink.Clear(p, 1.5f) && !(s.Flags & (TrackTunnel | TrackBridge | TrackGap)) && std::abs(p.y - s.Position.y) < 5.0f;
					weed.Path.push_back(p);
				}

				if (open)
				{
					sink.Move(std::move(weed));
					++made;
				}
			}
		}

		return made;
	}

	District DistrictAt(float distance, float length)
	{
		// Twelve stretches a lap: every district twice, never next to itself.
		constexpr District order[] = { District::Foundry, District::Tanks, District::Scrapyard, District::Cooling, District::CoalYard, District::OilField };
		const int part = static_cast<int>(std::floor(distance / std::max(length, 1.0f) * 12.0f));
		return order[(part % 6 + 6) % 6];
	}

	void HipRoof(FlatMesh& m, const glm::vec3& p, const glm::mat3& turn, float half, float height, int swatch)
	{
		const glm::vec3 corner[] = { p + turn * glm::vec3(-half, 0, -half), p + turn * glm::vec3(half, 0, -half), p + turn * glm::vec3(half, 0, half), p + turn * glm::vec3(-half, 0, half) };
		const glm::vec3 tip = p + Up * height;
		const glm::vec3 down = -Up;

		for (int k = 0; k < 4; ++k)
		{
			const glm::vec3& a = corner[k];
			const glm::vec3& b = corner[(k + 1) % 4];
			const glm::vec3 out = (a + b) * 0.5f - p + Up * half;
			m.Tri(a, b, tip, swatch, &out);
		}

		m.Quad(corner[0], corner[1], corner[2], corner[3], swatch, &down);
	}

	void ScrapStack(FlatMesh& m, const glm::vec3& p, float yaw, std::uint32_t pick)
	{
		// Pressed cars, no two rows alike: a dented slab, the darker glasshouse and bits of wheel.
		Engine::Dice dice{ pick * 7919u + 13u };
		const int high = 2 + dice.Pick(4);
		constexpr int paints[] = { EnvRust, EnvContainer1, EnvRustDark, EnvContainer0, EnvWhitePaint, EnvRust, EnvContainer2, EnvMetalDark };

		for (int k = 0; k < high; ++k)
		{
			const glm::mat3 r = RotY(yaw + dice.Range(-0.12f, 0.12f));
			const glm::vec3 at = p + glm::vec3(dice.Range(-0.2f, 0.2f), 0.28f + 0.82f * static_cast<float>(k), dice.Range(-0.2f, 0.2f));
			const int paint = paints[dice.Pick(8)];
			m.Box(at, { 0.88f, 0.26f, 2.1f }, r, paint);
			m.Box(at + r * glm::vec3(0, 0.34f, 0.1f), { 0.76f, 0.16f, 1.05f }, r, EnvGlassDark);
			m.Box(at + r * glm::vec3(0, 0.53f, 0.1f), { 0.72f, 0.04f, 0.95f }, r, paint);
			m.Box(at + r * glm::vec3(0, -0.02f, -2.12f), { 0.8f, 0.09f, 0.04f }, r, EnvMetal);

			for (const float x : { -0.86f, 0.86f })
			{
				for (const float z : { -1.3f, 1.3f })
				{
					if (dice.Chance(0.7f))
					{
						m.Cylinder(at + r * glm::vec3(x, -0.2f, z), r * glm::vec3(1, 0, 0), 0.29f, 0.09f, 12, EnvTire, EnvRust);
					}
				}
			}
		}
	}

	void CoalHeap(FlatMesh& m, const glm::vec3& p, float yaw, std::uint32_t pick)
	{
		Engine::Dice dice{ pick * 6151u + 7u };
		const float size = dice.Range(5.5f, 8.0f);
		const int swatch = pick % 3u == 0 ? EnvRustDark : EnvBlackPaint;
		std::vector<std::vector<glm::vec3>> rings;
		constexpr int Sides = 26;

		for (int row = 0; row <= 5; ++row)
		{
			const float t = static_cast<float>(row) / 5.0f;
			std::vector<glm::vec3> ring;

			for (int k = 0; k < Sides; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / Sides;
				const float wave = 1.0f + 0.1f * std::sin(a * 3.0f + static_cast<float>(pick % 7u)) + 0.05f * std::sin(a * 7.0f + t * 9.0f);
				ring.push_back(p + glm::vec3(std::cos(a) * size * (1.02f - t) * wave, size * 0.62f * t - 0.5f, std::sin(a) * size * (1.02f - t) * wave));
			}

			rings.push_back(std::move(ring));
		}

		m.Loft(rings, swatch, false, true);
		// The belt that feeds it, on trestles.
		const glm::mat3 r = RotY(yaw);
		const glm::vec3 top = p + r * glm::vec3(0, size * 0.62f + 1.4f, 0.4f);
		const glm::vec3 foot = p + r * glm::vec3(0, 0.6f, size + 9.0f);
		const glm::vec3 along = glm::normalize(top - foot);
		const glm::vec3 across = r * glm::vec3(1, 0, 0);
		const glm::mat3 frame(across, glm::normalize(glm::cross(along, across)) * -1.0f, along);
		const float half = glm::distance(top, foot) * 0.5f;
		m.Box((top + foot) * 0.5f, { 0.7f, 0.08f, half }, frame, EnvTire);

		for (const float x : { -0.8f, 0.8f })
		{
			m.Box((top + foot) * 0.5f + across * x, { 0.07f, 0.28f, half }, frame, EnvCraneYellow);
		}

		for (const float t : { 0.35f, 0.7f })
		{
			const glm::vec3 deck = glm::mix(foot, top, t);
			Beam(m, deck - across * 0.8f, { deck.x - across.x * 1.6f, p.y - 0.5f, deck.z - across.z * 1.6f }, 0.1f, EnvCraneYellow);
			Beam(m, deck + across * 0.8f, { deck.x + across.x * 1.6f, p.y - 0.5f, deck.z + across.z * 1.6f }, 0.1f, EnvCraneYellow);
		}
	}

	void CoolingTower(FlatMesh& m, const glm::vec3& p, float radius, float height)
	{
		std::vector<std::vector<glm::vec3>> rings;
		constexpr int Sides = 40;
		constexpr int Rows = 14;
		const auto wide = [&](float t) { return radius * (0.62f + 0.62f * (t - 0.72f) * (t - 0.72f) / 0.5184f * 0.62f + (t > 0.72f ? 0.35f * (t - 0.72f) : 0.0f)); };

		for (int row = 0; row <= Rows; ++row)
		{
			const float t = static_cast<float>(row) / Rows;
			std::vector<glm::vec3> ring;

			for (int k = 0; k < Sides; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / Sides;
				ring.push_back(p + glm::vec3(std::cos(a) * wide(t), 3.0f + (height - 3.0f) * t, std::sin(a) * wide(t)));
			}

			rings.push_back(std::move(ring));
		}

		m.Loft(rings, EnvConcrete, false, false);
		// Red and white hoops at the lip, dark inside, and the ring of legs it stands on.
		for (int k = 0; k < 4; ++k)
		{
			const float t = 0.98f - 0.05f * static_cast<float>(k);
			m.Cylinder(p + Up * (3.0f + (height - 3.0f) * t), Up, wide(t) + 0.12f, height * 0.024f, Sides, k % 2 ? EnvWhitePaint : EnvRedPaint, EnvBlackPaint);
		}

		for (int k = 0; k < 18; ++k)
		{
			const float a = glm::two_pi<float>() * static_cast<float>(k) / 18.0f;
			const float b = a + (k % 2 ? 0.17f : -0.17f);
			Beam(m, p + glm::vec3(std::cos(a) * radius * 1.04f, -1.0f, std::sin(a) * radius * 1.04f), p + glm::vec3(std::cos(b) * wide(0.0f), 3.2f, std::sin(b) * wide(0.0f)), 0.28f, EnvConcreteDark);
		}
	}

	void FoundryHall(PropSink& sink, const glm::vec3& p, float yaw)
	{
		FlatMesh& m = sink.Flat(p);
		const glm::mat3 r = RotY(yaw);
		const auto at = [&](float x, float y, float z) { return p + r * glm::vec3(x, y, z); };
		constexpr float Half = 13.0f;
		constexpr float Deep = 8.0f;
		constexpr float High = 11.0f;
		// Open to the road: columns, a saw-tooth roof, the back wall and the furnace at work inside.
		m.Box(at(0, -0.4f, 0), { Half, 0.55f, Deep }, r, EnvConcreteDark);
		m.Box(at(0, High * 0.5f + 0.2f, Deep - 0.2f), { Half, High * 0.5f + 0.2f, 0.15f }, r, EnvRustDark);

		for (int k = 0; k <= 4; ++k)
		{
			const float x = -Half + 0.4f + (2.0f * Half - 0.8f) * static_cast<float>(k) / 4.0f;

			for (const float z : { -Deep + 0.4f, Deep - 0.6f })
			{
				m.Box(at(x, High * 0.5f, z), { 0.22f, High * 0.5f, 0.3f }, r, EnvRust);
			}
		}

		m.Box(at(0, High, -Deep + 0.4f), { Half, 0.45f, 0.35f }, r, EnvCraneYellow);

		for (int k = 0; k < 4; ++k)
		{
			const float x0 = -Half + Half * 0.5f * static_cast<float>(k);
			const float x1 = x0 + Half * 0.5f;
			const glm::vec3 a = at(x0, High + 0.4f, -Deep);
			const glm::vec3 b = at(x1, High + 3.0f, -Deep);
			const glm::vec3 c = at(x1, High + 3.0f, Deep);
			const glm::vec3 d = at(x0, High + 0.4f, Deep);
			const glm::vec3 down = -Up;
			m.Quad(a, b, c, d, EnvMetalDark, &Up);
			m.Quad(a - Up * 0.1f, b - Up * 0.1f, c - Up * 0.1f, d - Up * 0.1f, EnvRustDark, &down);
			const glm::vec3 lit = r * glm::vec3(1, 0, 0);
			m.Quad(at(x1, High + 0.4f, -Deep), at(x1, High + 0.4f, Deep), c, b, EnvWindowWarm, &lit);
			const glm::vec3 front = r * glm::vec3(0, 0, -1);
			m.Tri(a, at(x1, High + 0.4f, -Deep), b, EnvRust, &front);
			const glm::vec3 rear = -front;
			m.Tri(d, at(x1, High + 0.4f, Deep), c, EnvRust, &rear);
		}

		// The furnace: a brick tower with a white-hot mouth, a runner of iron and the moulds.
		m.Cylinder(at(-6.0f, 3.8f, 3.0f), Up, 3.0f, 3.8f, 20, EnvRust, EnvRustDark);
		m.Cylinder(at(-6.0f, 8.4f, 3.0f), Up, 1.8f, 1.2f, 16, EnvMetalDark, EnvFlame);
		m.Box(at(-6.0f, 1.9f, -0.05f), { 0.95f, 0.85f, 0.25f }, r, EnvFlame);
		m.Box(at(-1.4f, 0.55f, -0.4f), { 4.0f, 0.12f, 0.24f }, r, EnvFlame);
		m.Box(at(-1.4f, 0.38f, -0.4f), { 4.1f, 0.2f, 0.42f }, r, EnvBlackPaint);

		for (int k = 0; k < 4; ++k)
		{
			const float x = 3.6f + 2.1f * static_cast<float>(k);
			m.Box(at(x, 0.7f, 0.6f), { 0.8f, 0.6f, 1.5f }, r, EnvBlackPaint);
			m.Box(at(x, 1.31f, 0.6f), { 0.58f, 0.02f, 1.25f }, r, k < 3 ? EnvFlame : EnvRustDark);
		}

		sink.Light(at(-3.0f, 4.0f, -4.0f), { 1.0f, 0.48f, 0.14f }, 2600.0f, 34.0f);
		// The ladle travels to the moulds and back over the men's heads.
		SceneryMover ladle;
		ladle.Name = "Ladle";
		ladle.Closed = true;
		ladle.Upright = true;
		ladle.Fixed = true;
		ladle.Speed = 1.6f;
		ladle.Path = { at(-5.0f, 4.6f, -2.0f), at(2.0f, 4.6f, -2.0f), at(9.5f, 4.6f, -1.9f), at(2.0f, 4.6f, -1.8f) };
		ladle.Mesh.Lathe({ { 0.0f, 0.0f }, { 0.95f, 0.05f }, { 1.25f, 1.9f }, { 1.1f, 1.9f }, { 1.0f, 1.65f } }, 18, EnvMetalDark, glm::vec3(0.0f));
		ladle.Mesh.Cylinder({ 0, 1.62f, 0 }, Up, 1.05f, 0.04f, 18, EnvFlame, EnvFlame);
		Beam(ladle.Mesh, { -1.3f, 1.4f, 0 }, { 0, 4.0f, 0 }, 0.07f, EnvMetalDark);
		Beam(ladle.Mesh, { 1.3f, 1.4f, 0 }, { 0, 4.0f, 0 }, 0.07f, EnvMetalDark);
		Beam(ladle.Mesh, { 0, 4.0f, 0 }, { 0, 6.0f, 0 }, 0.05f, EnvBlackPaint);
		sink.Move(std::move(ladle));
	}

	void Factory(FlatMesh& m, const glm::vec3& plot, float yaw, float hw, float hd, float h, std::uint32_t pick)
	{
		Engine::Dice dice{ pick * 4099u + 17u };
		const glm::mat3 r = RotY(yaw);
		// Not all on one line: where two of them touch, their walls must not share a plane.
		Engine::Dice mason{ pick * 6007u + 5u };
		const glm::vec3 p = plot + r * glm::vec3(mason.Range(-0.25f, 0.25f), mason.Range(0.0f, 0.1f), mason.Range(-0.25f, 0.25f));
		const auto at = [&](float x, float y, float z) { return p + r * glm::vec3(x, y, z); };
		constexpr int sheets[] = { EnvRustDark, EnvMetal, EnvContainer1, EnvRust, EnvContainer4, EnvMetalDark };
		const int sheet = sheets[dice.Pick(6)];
		const int trim = dice.Chance(0.5f) ? EnvCraneYellow : EnvConcrete;
		m.Box(at(0, 0.3f, 0), { hw + 0.15f, 1.3f, hd + 0.15f }, r, EnvConcreteDark);
		m.Box(at(0, h * 0.5f + 0.5f, 0), { hw, h * 0.5f, hd }, r, sheet);

		// Ribs in the sheet, a stripe round the top and patches that were mended with whatever there was.
		for (float x = -hw + 0.8f; x < hw; x += 1.6f)
		{
			for (const float z : { -hd - 0.03f, hd + 0.03f })
			{
				m.Box(at(x, h * 0.5f + 0.9f, z), { 0.11f, h * 0.5f - 0.5f, 0.07f }, r, sheet);
			}
		}

		m.Box(at(0, h + 0.1f, 0), { hw + 0.2f, 0.32f, hd + 0.2f }, r, trim);

		for (int k = 0; k < 4; ++k)
		{
			m.Box(at(dice.Range(-hw + 2.0f, hw - 2.0f), dice.Range(3.0f, h - 1.5f), -hd - 0.055f - 0.02f * static_cast<float>(k)), { dice.Range(0.8f, 1.7f), dice.Range(0.5f, 1.1f), 0.07f }, r, sheets[dice.Pick(6)]);
		}

		// A row of windows, half of them lit, a big door and a dock.
		for (float x = -hw + 2.0f; x < hw - 1.0f; x += 3.2f)
		{
			m.Box(at(x, h - 1.6f, -hd - 0.15f), { 1.2f, 0.6f, 0.07f }, r, dice.Chance(0.5f) ? EnvWindowWarm : EnvGlassDark);
		}

		const float door = dice.Range(-hw * 0.5f, hw * 0.5f);
		m.Box(at(door, 2.9f, -hd - 0.18f), { 2.4f, 2.3f, 0.09f }, r, EnvMetalDark);

		for (int k = 0; k < 7; ++k)
		{
			m.Box(at(door, 1.0f + 0.64f * static_cast<float>(k), -hd - 0.29f), { 2.3f, 0.05f, 0.03f }, r, EnvBlackPaint);
		}

		for (const float x : { -2.7f, 2.7f })
		{
			for (int k = 0; k < 4; ++k)
			{
				m.Box(at(door + x, 1.1f + 0.8f * static_cast<float>(k), -hd - 0.2f), { 0.2f, 0.4f, 0.12f }, r, k % 2 ? EnvBlackPaint : EnvChevronYellow);
			}
		}

		const int teeth = std::max(2, static_cast<int>(hw * 2.0f / 7.0f));
		const float tooth = hw * 2.0f / static_cast<float>(teeth);

		for (int k = 0; k < teeth; ++k)
		{
			const float x0 = -hw + tooth * static_cast<float>(k);
			const float x1 = x0 + tooth;
			const float low = h + 0.52f; // Clear of the walls' top edge.
			const float high = low + 2.2f;
			m.Quad(at(x0, low, -hd), at(x1, high, -hd), at(x1, high, hd), at(x0, low, hd), EnvMetalDark, &Up);
			const glm::vec3 side = r * glm::vec3(1, 0, 0);
			m.Quad(at(x1, low, -hd), at(x1, low, hd), at(x1, high, hd), at(x1, high, -hd), EnvWindowWarm, &side);

			for (const float z : { -1.0f, 1.0f })
			{
				const glm::vec3 out = r * glm::vec3(0, 0, z);
				m.Tri(at(x0, low, z * hd), at(x1, low, z * hd), at(x1, high, z * hd), sheet, &out);
			}
		}

		// Chimneys with their bands, and a fat duct down the wall.
		for (int k = dice.Pick(3); k >= 0; --k)
		{
			const glm::vec3 foot = at(hw * (0.55f * static_cast<float>(k - 1) + dice.Range(-0.12f, 0.12f)), 0.0f, hd * dice.Range(0.2f, 0.7f));
			const float top = h + dice.Range(9.0f, 20.0f);
			m.Cone(foot + Up * (h * 0.5f), Up, 1.15f, 0.8f, top - h * 0.5f, 14, dice.Chance(0.5f) ? EnvConcrete : EnvRust);
			m.Cylinder(foot + Up * (top - 1.0f), Up, 0.98f, 0.6f, 14, EnvRedPaint, EnvBlackPaint);
			m.Cylinder(foot + Up * (top - 3.4f), Up, 1.0f, 0.6f, 14, EnvWhitePaint, EnvWhitePaint);
		}

		const float duct = door > 0.0f ? -hw * 0.6f : hw * 0.6f;
		Beam(m, at(duct, 1.6f, -hd - 0.8f), at(duct, h + 1.6f, -hd - 0.8f), 0.55f, EnvMetal, 14);
		Beam(m, at(duct, h + 1.4f, -hd - 0.9f), at(duct, h + 1.4f, -hd + 3.0f), 0.55f, EnvMetal, 14);
	}

	void MagnetCrane(PropSink& sink, const glm::vec3& p, float yaw)
	{
		FlatMesh& m = sink.Flat(p);
		const glm::mat3 r = RotY(yaw);

		for (const float x : { -1.5f, 1.5f })
		{
			// Tracks.
			m.Box(p + r * glm::vec3(x, 0.55f, 0), { 0.45f, 0.5f, 2.6f }, r, EnvTire);

			for (int k = -2; k <= 2; ++k)
			{
				m.Cylinder(p + r * glm::vec3(x, 0.45f, static_cast<float>(k)), r * glm::vec3(1, 0, 0), 0.36f, 0.47f, 12, EnvMetalDark, EnvMetalDark);
			}
		}

		SceneryMover top;
		top.Name = "Magnet crane";
		top.At = p + Up * 1.2f;
		top.Yaw = yaw;
		top.Spin = 0.24f;
		FlatMesh& t = top.Mesh;
		const glm::mat3 one(1.0f);
		t.Cylinder({ 0, 0.1f, 0 }, Up, 1.3f, 0.15f, 18, EnvMetalDark, EnvMetalDark);
		t.Box({ 0.3f, 1.2f, 0.9f }, { 1.5f, 1.0f, 1.9f }, one, EnvCraneYellow);
		t.Box({ -0.9f, 1.5f, -1.3f }, { 0.65f, 1.0f, 0.75f }, one, EnvGlassDark);
		t.Box({ -0.9f, 2.55f, -1.3f }, { 0.72f, 0.07f, 0.82f }, one, EnvCraneYellow);
		t.Box({ 0.3f, 0.9f, 2.9f }, { 1.4f, 0.6f, 0.3f }, one, EnvBlackPaint);
		Beam(t, { 0.5f, 1.4f, -1.0f }, { 0.5f, 8.2f, -5.6f }, 0.24f, EnvCraneYellow, 8);
		Beam(t, { 0.5f, 8.2f, -5.6f }, { 0.5f, 7.2f, -9.4f }, 0.2f, EnvCraneYellow, 8);
		Beam(t, { 0.5f, 2.6f, 1.6f }, { 0.5f, 8.2f, -5.6f }, 0.04f, EnvBlackPaint, 4);
		Beam(t, { 0.5f, 7.2f, -9.4f }, { 0.5f, 4.6f, -9.4f }, 0.04f, EnvBlackPaint, 4);
		t.Cylinder({ 0.5f, 4.4f, -9.4f }, Up, 0.95f, 0.22f, 20, EnvRust, EnvMetalDark);
		ScrapStack(t, { 0.5f, 3.3f, -9.4f }, 0.3f, 2u);
		sink.Move(std::move(top));
	}

	void Pylon(FlatMesh& m, const glm::vec3& p, float yaw, float height)
	{
		const glm::mat3 r = RotY(yaw);
		const auto leg = [&](float x, float z, float t) { return p + r * glm::vec3(x * glm::mix(3.0f, 0.5f, t), height * t - 0.6f, z * glm::mix(3.0f, 0.5f, t)); };
		constexpr int Bays = 7;

		for (int k = 0; k < Bays; ++k)
		{
			const float t0 = static_cast<float>(k) / Bays;
			const float t1 = static_cast<float>(k + 1) / Bays;
			constexpr glm::vec2 corner[] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };

			for (int c = 0; c < 4; ++c)
			{
				const glm::vec2 a = corner[c];
				const glm::vec2 b = corner[(c + 1) % 4];
				Beam(m, leg(a.x, a.y, t0), leg(a.x, a.y, t1), 0.11f, EnvMetal, 4);
				Beam(m, leg(a.x, a.y, t0), leg(b.x, b.y, t1), 0.06f, EnvMetal, 4);
				Beam(m, leg(b.x, b.y, t0), leg(a.x, a.y, t1), 0.06f, EnvMetal, 4);
			}
		}

		for (const float t : { 0.7f, 0.86f, 0.975f })
		{
			const float reach = t < 0.8f ? 6.5f : t < 0.9f ? 5.2f : 3.8f;
			const float at = std::min(t + 0.6f / height, 1.0f);

			// The ring in the mast that carries them.
			for (const float x : { -1.0f, 1.0f })
			{
				Beam(m, leg(x, -1.0f, at), leg(x, 1.0f, at), 0.08f, EnvMetal, 4);
				Beam(m, leg(-1.0f, x, at), leg(1.0f, x, at), 0.08f, EnvMetal, 4);
			}

			for (const float x : { -1.0f, 1.0f })
			{
				const glm::vec3 tip = p + r * glm::vec3(x * reach, height * t, 0);
				Beam(m, p + r * glm::vec3(0, height * t, 0), tip, 0.1f, EnvMetal, 4);
				Beam(m, p + r * glm::vec3(0, height * t + 1.3f, 0), tip, 0.06f, EnvMetal, 4);
				m.Cylinder(tip - Up * 0.7f, Up, 0.14f, 0.65f, 8, EnvGlassDark, EnvGlassDark);
			}
		}
	}

} // namespace TakedownRush
