#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Kit.h"

#include "Sim/Teams.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>

// THE COLOSSEUM: a reservoir dug under the city and never filled with water. Two tiers of bare
// concrete, full to the roof, a cube of screens over the middle, one square of sky.
namespace SuperStrikers::Grounds
{

	namespace
	{

		constexpr float Roof = 27.0f;

		// A quarter of a bowl between the far side and an end: the same steps, bent round.
		void Corner(Ground& g, const glm::vec2& centre, float side, float radius, int rows, float depth, float rise, float base, float tile)
		{
			UvMesh& mesh = g.Uv("Terrace:corners");
			constexpr int Cuts = 10;

			for (int r = 0; r < rows; ++r)
			{
				const float r0 = radius + depth * static_cast<float>(r);
				const float r1 = r0 + depth;
				const float top = base + rise * static_cast<float>(r + 1);

				for (int k = 0; k < Cuts; ++k)
				{
					const auto out = [&](int i)
					{
						const float a = 0.5f * Pi * static_cast<float>(i) / Cuts;
						return glm::vec3(side * std::sin(a), 0, -std::cos(a));
					};
					const glm::vec3 c(centre.x, 0, centre.y);
					const glm::vec3 a = out(k);
					const glm::vec3 b = out(k + 1);
					const float u0 = r0 * 0.5f * Pi * static_cast<float>(k) / Cuts / tile;
					const float u1 = r0 * 0.5f * Pi * static_cast<float>(k + 1) / Cuts / tile;
					const glm::vec3 low(0, top - rise, 0);
					const glm::vec3 high(0, top, 0);
					mesh.Quad(c + a * r0 + low, c + b * r0 + low, c + b * r0 + high, c + a * r0 + high, { u0, rise / tile }, { u1, rise / tile }, { u1, 0 }, { u0, 0 }, -(a + b));
					mesh.Quad(c + a * r0 + high, c + b * r0 + high, c + b * r1 + high, c + a * r1 + high, { u0, depth / tile }, { u1, depth / tile }, { u1, 0 }, { u0, 0 }, { 0, 1, 0 });
				}

				// People in short straight rows.
				const float at = r0 + depth * 0.55f;
				const int lots = std::max(static_cast<int>(0.5f * Pi * at / 4.2f), 1);

				for (int k = 0; k < lots; ++k)
				{
					const auto spot = [&](float t)
					{
						const float a = 0.5f * Pi * t;
						return glm::vec3(centre.x + side * std::sin(a) * at, top, centre.y - std::cos(a) * at);
					};
					const glm::vec3 a = spot((static_cast<float>(k) + 0.03f) / static_cast<float>(lots));
					const glm::vec3 b = spot((static_cast<float>(k) + 0.97f) / static_cast<float>(lots));
					const float m = 0.5f * Pi * (static_cast<float>(k) + 0.5f) / static_cast<float>(lots);
					g.Row(side < 0.0f ? b : a, side < 0.0f ? a : b, { -side * std::sin(m), std::cos(m) }, 0.9f);
				}
			}
		}

		void Banner(Ground& g, const glm::vec3& top, float yaw, float half, float drop, int which)
		{
			// Hung from a bar, stirring in the draught.
			Mover cloth;
			cloth.Name = "Banner";
			cloth.Material = "Banner" + std::to_string(which);
			constexpr int Rows = 10;

			for (int r = 0; r < Rows; ++r)
			{
				const auto point = [&](int i, float x)
				{
					const float t = static_cast<float>(i) / Rows;
					return glm::vec3(x, -drop * t, 0.16f * std::sin(t * 5.0f + static_cast<float>(which)) * t);
				};
				const float v0 = static_cast<float>(r) / Rows;
				const float v1 = static_cast<float>(r + 1) / Rows;
				cloth.Uv.Quad(point(r + 1, -half), point(r + 1, half), point(r, half), point(r, -half), { 0, v1 }, { 1, v1 }, { 1, v0 }, { 0, v0 });
			}

			const float phase = top.x * 0.4f;
			cloth.Moves = { GroundMotion::Hanging, phase };
			cloth.Rest = { top, glm::angleAxis(yaw, glm::vec3(0, 1, 0)) };
			g.Movers.push_back(std::move(cloth));
			const glm::mat3 turn = Yaw(yaw);
			Tube(g.Flat("Props:hangings"), top - turn[0] * (half + 0.15f), top + turn[0] * (half + 0.15f), 0.05f, 10, Steel);

			for (const float s : { -0.8f, 0.8f })
			{
				Tube(g.Flat("Props:hangings"), top + turn[0] * (s * half), { top.x + turn[0].x * s * half, Roof, top.z + turn[0].z * s * half }, 0.02f, 6, SteelDark, false);
			}
		}

		// Two with a club's badge and name, two by somebody with a spray can.
		TextureImage PaintBanner(int which, int team, const Colours& colors)
		{
			const TeamInfo& info = GetTeam(team);
			Picture cloth(512, 1024, colors.Main);
			const glm::vec3 ink = glm::dot(colors.Main, glm::vec3(0.33f)) > 0.5f ? glm::vec3(0.06f) : glm::vec3(0.94f, 0.92f, 0.86f);

			if (which < 2)
			{
				cloth.Rect(0, 640, 512, 384, colors.Second);
				cloth.Disc({ 256, 330 }, 190, colors.Second);
				cloth.Ring({ 256, 330 }, 196, 14, colors.Accent);
				cloth.Text(info.Short, { 256, 330 }, 150, 320, Type::Poster, glm::dot(colors.Second, glm::vec3(0.33f)) > 0.5f ? glm::vec3(0.06f) : glm::vec3(0.94f));
				cloth.Text(which % 2 ? "AWAY END" : "HOME END", { 256, 850 }, 84, 440, Type::Poster, colors.Accent);
			}
			else
			{
				cloth.Stripes(0, 0, 512, 1024, 256, 0.6f, colors.Main, glm::mix(colors.Main, colors.Second, 0.7f));
				cloth.Graffiti(info.Captain, { 256, 250 }, 120, 460, colors.Accent, ink, glm::vec3(0.04f), ink, 21u + static_cast<std::uint32_t>(which));
				cloth.Graffiti(info.Short, { 256, 640 }, 210, 460, ink, colors.Accent, glm::vec3(0.04f), colors.Second, 27u + static_cast<std::uint32_t>(which));
			}

			cloth.Weather(0.4f, colors.Main * 0.6f, 5u + static_cast<std::uint32_t>(which));
			return cloth.ToImage();
		}

		// Four screens back to back on cables, a ring of light under them.
		void Jumbotron(Ground& g, const glm::vec3& centre, float half)
		{
			const float h = half * 9.0f / 16.0f;
			FlatMesh& props = g.Flat("Props:jumbotron");
			props.Box(centre, { half - 0.05f, h + 0.3f, half - 0.05f }, glm::mat3(1.0f), Black);

			for (int side = 0; side < 4; ++side)
			{
				const glm::mat3 turn = Yaw(0.5f * Pi * static_cast<float>(side));
				ScreenSpot screen;
				screen.Centre = centre + turn[2] * (half + 0.16f);
				screen.Right = turn[0];
				screen.HalfWidth = half - 0.12f;
				screen.HalfHeight = h - 0.06f;
				screen.View = side % 2 ? 0 : 1;
				g.Screens.push_back(screen);
				props.Box(centre + turn[2] * (half + 0.02f), { half, h, 0.09f }, turn, PlasticDark);

				for (const float s : { -1.0f, 1.0f })
				{
					props.Box(centre + turn * glm::vec3(0, s * (h + 0.12f), half + 0.08f), { half + 0.2f, 0.16f, 0.2f }, turn, SteelDark);
					props.Box(centre + turn * glm::vec3(s * (half + 0.03f), 0, half + 0.08f), { 0.14f, h + 0.2f, 0.18f }, turn, SteelDark);
				}

				// The words that run under each.
				g.Flat("Glows:jumbotron").Box(centre + turn * glm::vec3(0, -h - 0.55f, half + 0.1f), { half, 0.09f, 0.05f }, turn, side % 2 ? GlowAway : GlowHome);
				props.Box(centre + turn * glm::vec3(0, -h - 0.55f, half - 0.05f), { half + 0.05f, 0.24f, 0.12f }, turn, Black);
				const glm::vec3 up = centre + turn * glm::vec3(half * 0.8f, h + 0.3f, half * 0.8f);
				Tube(props, up, glm::vec3(centre.x, 0, centre.z) + (up - centre) * glm::vec3(1.9f, 0, 1.9f) + glm::vec3(0, Roof + 0.5f, 0), 0.05f, 8, Steel);
			}

			Truss(props, centre + glm::vec3(-half, h + 0.9f, 0), centre + glm::vec3(half, h + 0.9f, 0), 0.35f, 1.2f, 0.05f, Steel);
			Truss(props, centre + glm::vec3(0, h + 0.9f, -half), centre + glm::vec3(0, h + 0.9f, half), 0.35f, 1.2f, 0.05f, Steel);
			Lamp under;
			under.Position = centre - glm::vec3(0, h + 1.2f, 0);
			under.Color = { 0.7f, 0.84f, 1.0f };
			under.Intensity = 150.0f;
			under.Range = 24.0f;
			under.Screen = true;
			g.Lamps.push_back(under);
		}

		// A spot on the roof's edge that wanders over the pitch and the stands.
		void Sweeper(Ground& g, const glm::vec3& at, float phase, float reach)
		{
			Mover head;
			head.Name = "Sweeper";
			head.Material = "Props";
			head.Shadows = false;
			head.Flat.Cylinder({ 0, 0, -0.1f }, { 0, 0, -1 }, 0.26f, 0.42f, 20, Black, SteelDark, true);
			head.Moves = { GroundMotion::Sweeper, phase, reach };
			head.Rest.At = at;
			Lamp beam;
			beam.Position = { 0, 0, -0.65f };
			beam.Direction = { 0, 0, -1 };
			beam.Club = at.x < 0.0f ? 0 : 1;
			beam.Intensity = 1500.0f;
			beam.Range = 55.0f;
			beam.Cone = 0.1f;
			head.Lamps.push_back(beam);
			g.Movers.push_back(std::move(head));
		}

	} // namespace

	void BuildColosseum(Ground& g)
	{
		const float hl = g.P.HalfLength;
		const float hw = g.P.HalfWidth;
		g.Material("Terrace",
			[](const std::string& name)
			{
				Picture step(1024, 1024, glm::vec3(0.4f));
				step.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 1024.0f;
						const float v = static_cast<float>(y) / 1024.0f;
						const float large = TileFbm(u, v, 3, 5, 3u);
						c = glm::mix(glm::vec3(0.27f, 0.265f, 0.26f), glm::vec3(0.42f, 0.41f, 0.385f), large) * (0.8f + 0.36f * TileFbm(u, v, 60, 3, 4u));
						c = glm::mix(c, glm::vec3(0.13f, 0.125f, 0.12f), 0.5f * glm::smoothstep(0.55f, 0.72f, TileFbm(u, v, 9, 4, 5u)));
						c = Hash(x / 6, y / 6, 6u) > 0.9985f ? c * 0.45f : c; // Gum.
					});
				return FromPicture(name, step.ToImage(), 1.0f, 0.86f, 0.3f);
			});
		g.Material("Cast",
			[](const std::string& name)
			{
				// Shuttered concrete: boards' grain across it, tie holes, water that has found its way in.
				Picture wall(1024, 1024, glm::vec3(0.3f));
				wall.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 1024.0f;
						const float v = static_cast<float>(y) / 1024.0f;
						const float board = std::floor(v * 24.0f);
						c = glm::vec3(0.33f, 0.325f, 0.31f) * (0.72f + 0.2f * Hash(static_cast<int>(board), 1, 3u) + 0.36f * TileFbm(u, v, 6, 5, 4u));
						c *= 1.0f - 0.4f * (1.0f - glm::smoothstep(0.02f, 0.07f, glm::fract(v * 24.0f)));
						const float seam = std::abs(glm::fract(u * 4.0f) - 0.5f) * 256.0f;
						c *= 1.0f - 0.5f * (1.0f - glm::smoothstep(1.0f, 3.0f, seam));
						const glm::vec2 tie(glm::fract(u * 4.0f) - 0.25f, glm::fract(v * 4.0f) - 0.5f);
						c *= 1.0f - 0.6f * (1.0f - glm::smoothstep(0.022f, 0.032f, glm::length(tie)));
						const float leak = glm::smoothstep(0.58f, 0.75f, TileFbm(u, v * 0.25f, 16, 4, 8u));
						c = glm::mix(c, glm::vec3(0.14f, 0.15f, 0.13f), 0.55f * leak);
					});
				return FromPicture(name, wall.ToImage(), 1.5f, 0.84f, 0.3f);
			});

		const float far = -(hw + FarClear);
		const float end = hl + EndClear;
		constexpr float Tile = 3.6f;
		// Both tiers, one bowl: straight along the far side and the ends, bent at the corners.
		const float bend = 3.0f; // Radius at the first step.
		const glm::vec2 corner(end - bend, far + bend);
		const int low = 11;
		const int high = 9;
		constexpr float LowDepth = 0.86f;
		constexpr float LowRise = 0.42f;
		constexpr float HighDepth = 0.86f;
		constexpr float HighRise = 0.58f;
		const float upper = LowDepth * low + 0.2f;
		const float ledge = LowRise * low + 2.7f; // The second tier's foot.
		const float nearEnd = hw - 1.0f;

		for (int tier = 0; tier < 2; ++tier)
		{
			const float back = tier ? upper : 0.0f;
			const float base = tier ? ledge : 0.0f;
			const int rows = tier ? high : low;
			const float depth = tier ? HighDepth : LowDepth;
			const float rise = tier ? HighRise : LowRise;
			Steps(g, tier ? "Terrace:farhigh" : "Terrace:farlow", { -corner.x, 0, far - back }, { corner.x, 0, far - back }, { 0, 1 }, rows, depth, rise, Tile, 0.94f);
			Steps(g, tier ? "Terrace:lefthigh" : "Terrace:leftlow", { -end - back, 0, nearEnd }, { -end - back, 0, corner.y }, { 1, 0 }, rows, depth, rise, Tile, 0.92f);
			Steps(g, tier ? "Terrace:righthigh" : "Terrace:rightlow", { end + back, 0, corner.y }, { end + back, 0, nearEnd }, { -1, 0 }, rows, depth, rise, Tile, 0.92f);

			if (base > 0.0f)
			{
				// Steps builds from the ground: lift what it made.
				for (const char* key : { "Terrace:farhigh", "Terrace:lefthigh", "Terrace:righthigh" })
				{
					for (auto& v : g.Uv(key).Vertices())
					{
						v.Position.y += base;
					}
				}

				for (auto row = g.Fans.end() - 3 * rows; row != g.Fans.end(); ++row)
				{
					row->From.y += base;
					row->To.y += base;
				}
			}

			Corner(g, { -corner.x, corner.y }, -1.0f, bend + back, rows, depth, rise, base, Tile);
			Corner(g, { corner.x, corner.y }, 1.0f, bend + back, rows, depth, rise, base, Tile);
		}

		// The front of the upper tier: a parapet all the way round, with a strip of light in it.
		std::vector<glm::vec3> line{ { -end - upper, 0, nearEnd } };

		for (int k = 0; k <= 10; ++k)
		{
			const float a = 0.5f * Pi * (1.0f - static_cast<float>(k) / 10.0f);
			line.push_back({ -corner.x - std::sin(a) * (bend + upper), 0, corner.y - std::cos(a) * (bend + upper) });
		}

		for (int k = 0; k <= 10; ++k)
		{
			const float a = 0.5f * Pi * static_cast<float>(k) / 10.0f;
			line.push_back({ corner.x + std::sin(a) * (bend + upper), 0, corner.y - std::cos(a) * (bend + upper) });
		}

		line.push_back({ end + upper, 0, nearEnd });
		FlatMesh& props = g.Flat("Props:tiers");
		UvMesh& cast = g.Uv("Cast:tiers");

		for (std::size_t i = 1; i < line.size(); ++i)
		{
			const glm::vec3 a = line[i - 1];
			const glm::vec3 b = line[i];
			const glm::vec3 along = glm::normalize(b - a);
			const glm::vec3 middle = (a + b) * 0.5f;
			const glm::vec3 inward = glm::normalize(glm::cross(along, glm::vec3(0, 1, 0))) * -1.0f;
			const float half = glm::length(b - a) * 0.5f;
			const glm::mat3 turn(along, glm::vec3(0, 1, 0), glm::cross(along, glm::vec3(0, 1, 0)));
			const glm::vec3 in = glm::dot(inward, -middle) > 0.0f ? inward : -inward;
			cast.Box(middle + in * 0.12f + glm::vec3(0, ledge + 0.25f, 0), { half + 0.04f, 0.85f, 0.14f }, turn, 4.0f);
			g.Flat(i % 2 ? "Glows:tierA" : "Glows:tierB").Box(middle + in * 0.275f + glm::vec3(0, ledge + 0.55f, 0), { half, 0.07f, 0.02f }, turn, middle.x < 0.0f ? GlowHome : GlowAway);
			// The slab under it, and its underside.
			cast.Box(middle - in * 1.6f + glm::vec3(0, ledge - 0.42f, 0), { half + 0.3f, 0.2f, 1.8f }, turn, 4.0f);
		}

		for (float x = -corner.x; x <= corner.x + 0.1f; x += std::max(corner.x / 3.0f, 5.0f))
		{
			props.Cylinder({ x, (ledge + LowRise * low) * 0.5f, far - upper - 0.5f }, { 0, 1, 0 }, 0.34f, (ledge - LowRise * low) * 0.5f, 22, Concrete, Concrete, true);
		}

		NearTerrace(g, "Terrace", 3.6f, hl + 6.0f, 9, Tile, 0.9f);

		// The hole it is all in.
		const float x1 = end + upper + HighDepth * high + 1.6f;
		const float z0 = far - upper - HighDepth * high - 1.6f;
		const float z1 = hw + 58.0f;
		g.Material("Aisle", [](const std::string& name) { return FromPicture(name, Engine::Procedural::MakeConcreteTexture({ 0.62f, 0.6f, 0.57f }, { 0.3f, 0.3f, 0.3f }, 5u), 1.0f, 0.82f, 0.3f); });
		Surround(g, "Aisle", -x1, x1, z0, z1, 5.0f);
		UvMesh& walls = g.Uv("Cast:walls");
		const auto wall = [&](const glm::vec3& centre, const glm::vec3& right, float half)
		{
			for (float s = -half; s < half - 0.01f; s += 12.0f)
			{
				const float w = std::min(12.0f, half - s) * 0.5f;
				Sheet(walls, centre + right * (s + w) + glm::vec3(0, Roof * 0.5f, 0), right, { 0, -1, 0 }, w, Roof * 0.5f, 7.0f);
			}
		};
		wall({ 0, 0, z0 }, { 1, 0, 0 }, x1);
		wall({ 0, 0, z1 }, { -1, 0, 0 }, x1);
		wall({ -x1, 0, (z0 + z1) * 0.5f }, { 0, 0, -1 }, (z1 - z0) * 0.5f);
		wall({ x1, 0, (z0 + z1) * 0.5f }, { 0, 0, 1 }, (z1 - z0) * 0.5f);
		const float ox = hl * 0.92f;
		const float oz = hw * 0.92f;
		UvMesh& roof = g.Uv("Cast:roof");
		const auto ceiling = [&](float a, float b, float c, float d)
		{
			Sheet(roof, { (a + b) * 0.5f, Roof, (c + d) * 0.5f }, { 1, 0, 0 }, { 0, 0, -1 }, (b - a) * 0.5f, (d - c) * 0.5f, 7.0f);
			Sheet(roof, { (a + b) * 0.5f, Roof + 1.2f, (c + d) * 0.5f }, { 1, 0, 0 }, { 0, 0, 1 }, (b - a) * 0.5f, (d - c) * 0.5f, 7.0f);
		};
		ceiling(-x1, x1, z0, -oz);
		ceiling(-x1, x1, oz, z1);
		ceiling(-x1, -ox, -oz, oz);
		ceiling(ox, x1, -oz, oz);

		// The shaft up to the street, ribs under the roof, ducts.
		for (const float s : { -1.0f, 1.0f })
		{
			Sheet(roof, { 0, Roof + 4.5f, s * oz }, { s, 0, 0 }, { 0, -1, 0 }, ox, 4.5f, 7.0f);
			Sheet(roof, { s * ox, Roof + 4.5f, 0 }, { 0, 0, -s }, { 0, -1, 0 }, oz, 4.5f, 7.0f);
			g.Uv("Cast:tiers").Box({ 0, Roof - 0.5f, s * (oz + 0.45f) }, { ox + 0.9f, 0.5f, 0.45f }, glm::mat3(1.0f), 4.0f);
			g.Uv("Cast:tiers").Box({ s * (ox + 0.45f), Roof - 0.5f, 0 }, { 0.45f, 0.5f, oz + 0.9f }, glm::mat3(1.0f), 4.0f);
			Tube(props, { -x1, Roof - 2.2f, s < 0.0f ? z0 + 3.0f : hw + 12.0f }, { x1, Roof - 2.2f, s < 0.0f ? z0 + 3.0f : hw + 12.0f }, 0.8f, 24, Steel);
		}

		for (float x = -x1 + 5.0f; x < x1; x += 8.5f)
		{
			g.Uv("Cast:tiers").Box({ x, Roof - 0.45f, (z0 - oz) * 0.5f }, { 0.35f, 0.45f, (-oz - z0) * 0.5f - 0.95f }, glm::mat3(1.0f), 4.0f);
			g.Uv("Cast:tiers").Box({ x, Roof - 0.45f, (z1 + oz) * 0.5f }, { 0.35f, 0.45f, (z1 - oz) * 0.5f - 0.95f }, glm::mat3(1.0f), 4.0f);
		}

		Jumbotron(g, { 0, 20.6f, -1.0f }, std::clamp(hw * 0.32f, 3.9f, 6.2f));

		// Banners along the back of the lower tier's sky, flags of both sides.
		int which = 0;

		for (const float t : { -0.86f, -0.52f, 0.52f, 0.86f })
		{
			Banner(g, { t * corner.x, Roof - 2.4f, z0 + 7.5f }, 0.0f, 2.1f, 6.4f, (t < 0.0f ? 0 : 1) + (which++ % 2) * 2);
		}

		for (const float side : { -1.0f, 1.0f })
		{
			Banner(g, { side * (x1 - 7.5f), Roof - 2.4f, -hw * 0.45f }, -side * 0.5f * Pi, 2.1f, 6.4f, side < 0.0f ? 0 : 1);
			Banner(g, { side * (x1 - 7.5f), Roof - 2.4f, hw * 0.45f }, -side * 0.5f * Pi, 2.1f, 6.4f, side < 0.0f ? 2 : 3);

			for (const float z : { -1.0f, 1.0f })
			{
				Sweeper(g, { side * (ox + 1.5f), Roof - 1.6f, z * (oz + 1.5f) }, side * 2.0f + z, hl);
			}
		}

		// Work lights over the stands: nobody sits in the dark.
		for (float x = -corner.x; x <= corner.x + 0.1f; x += std::max(corner.x * 0.5f, 7.0f))
		{
			for (const auto& [y, z] : { std::pair{ ledge - 0.75f, far - upper + 1.0f }, std::pair{ Roof - 1.2f, far - upper - 3.0f } })
			{
				const bool top = y > 15.0f;
				g.Flat("Glows:work").Box({ x, y + 0.04f, z }, { 1.3f, 0.05f, 0.09f }, glm::mat3(1.0f), GlowWarm);
				props.Box({ x, y + 0.14f, z }, { 1.4f, 0.06f, 0.14f }, glm::mat3(1.0f), SteelDark);
				Lamp lamp;
				lamp.Position = { x, y - 0.1f, z };
				lamp.Direction = glm::normalize(glm::vec3(0, -1, top ? -0.25f : 0.35f));
				lamp.Color = { 1.0f, 0.8f, 0.58f };
				lamp.Intensity = top ? 420.0f : 42.0f;
				lamp.Range = top ? 26.0f : 12.0f;
				lamp.Cone = 1.15f;
				g.Lamps.push_back(lamp);
			}
		}

		for (const float side : { -1.0f, 1.0f })
		{
			for (const float z : { -0.6f, 0.5f })
			{
				Lamp lamp;
				lamp.Position = { side * (end + upper + 2.0f), Roof - 1.4f, z * hw };
				lamp.Direction = glm::normalize(glm::vec3(side * 0.2f, -1, 0));
				lamp.Color = { 1.0f, 0.8f, 0.58f };
				lamp.Intensity = 420.0f;
				lamp.Range = 27.0f;
				lamp.Cone = 1.15f;
				g.Lamps.push_back(lamp);
				g.Flat("Glows:work").Box(lamp.Position + glm::vec3(0, 0.15f, 0), { 0.09f, 0.05f, 1.3f }, glm::mat3(1.0f), GlowWarm);
			}
		}

		for (const Flood& flood : StadiumFloods(g.Stadium, g.P))
		{
			FloodBank(g.Flat("Props:floods"), g.Uv("Flood"), flood);
			Tube(g.Flat("Props:floods"), flood.Position + glm::vec3(0, 0.9f, 0), { flood.Position.x, Roof, flood.Position.z }, 0.06f, 8, SteelDark);
		}

		for (const float side : { -1.0f, 1.0f })
		{
			g.Fumes.push_back({ Fume::Flare, { side * corner.x * 0.62f, LowRise * 4.0f + 1.9f, far - LowDepth * 3.5f }, { 0, 1, 0.1f }, 1.0f, glm::vec3(1.0f), 0.0f, side < 0.0f ? 0 : 1 });
		}

		for (int k = 0; k < 14; ++k)
		{
			const int r = 1 + (k * 3) % (low - 1);
			g.Flags.push_back({ g.Random(-corner.x, corner.x) * 0.96f, LowRise * static_cast<float>(r + 1), far - LowDepth * (static_cast<float>(r) + 0.55f), 0.0f });
		}
	}

} // namespace SuperStrikers::Grounds

namespace SuperStrikers::Bake
{

	void AddClubBanners(Swim::AssetBaker::Baker& baker)
	{
		for (int which = 0; which < 4; ++which)
		{
			EachClub(which % 2 == 0, [&](int team, bool swapped) { baker.AddPhoto(GetClubPicture(team, "Banner " + std::to_string(which), swapped), [=] { return ToPicture(Grounds::PaintBanner(which, team, ColoursIn(team, swapped))); }, 88); });
			Engine::MaterialAsset cloth;
			cloth.BaseColor = glm::vec4(1.0f);
			cloth.Roughness = 0.92f;
			cloth.DoubleSided = true;
			cloth.Rain = Engine::MaterialRain::World;
			AddMaterial(baker, "Materials/Grounds/Colosseum/Banner" + std::to_string(which) + ".swimmat", cloth);
		}
	}

} // namespace SuperStrikers::Bake
