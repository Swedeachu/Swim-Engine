#include "Tools/Bake/Kit.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>

// SKYLINE CAGE: a painted court forty floors up. Scaffolding for stands, neon on every tower
// round it, billboards tuned to the match, the traffic a thread of light far below.
namespace SuperStrikers::Grounds
{

	namespace
	{

		constexpr float Street = -132.0f;

		// A neon tube bent through points, and its light.
		void Neon(Ground& g, const std::vector<glm::vec3>& points, float radius, int glow, const std::string& key = "Glows:neon")
		{
			for (std::size_t i = 1; i < points.size(); ++i)
			{
				Tube(g.Flat(key), points[i - 1], points[i], radius, 8, glow);
			}
		}

		// A sign of lit letters on its own board.
		void Sign(Ground& g, const std::string& key, const char* text, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& up, float halfRight, float halfUp, const glm::vec3& color)
		{
			g.Material(key,
				[text, color, halfRight, halfUp](const std::string& name)
				{
					constexpr int W = 1024;
					const int H = std::max(static_cast<int>(W * halfUp / halfRight) / 4 * 4, 64);
					Picture off(W, H, glm::vec3(0.035f, 0.035f, 0.05f));
					Picture lit(W, H, glm::vec3(0.0f));
					const float size = static_cast<float>(H) * 0.62f;
					const Mask mask = Letter(text, size, Type::Wide, 0.0f, 1.0f, 0.0f, 1u, 24);
					const float squeeze = std::min(1.0f, static_cast<float>(W) * 0.94f / static_cast<float>(std::max(mask.Width - 48, 1)));
					const Mask word = Letter(text, size, Type::Wide, 0.0f, squeeze, 0.0f, 1u, 24);
					const std::vector<float> away = Spread(word);
					const int x0 = (W - word.Width) / 2;
					const int y0 = static_cast<int>(static_cast<float>(H) * 0.5f + size * 0.5f) - word.Baseline;

					for (int y = 0; y < word.Height; ++y)
					{
						for (int x = 0; x < word.Width; ++x)
						{
							// A tube round the edge of each letter, its faint fill, and what spills on the board.
							const float in = word.At(x, y);
							const float d = away[static_cast<std::size_t>(y * word.Width + x)];
							const float edge = in > 0.0f && in < 1.0f ? 1.0f : std::exp(-d * d / 9.0f) * (in > 0.5f ? 0.0f : 1.0f);
							lit.Blend(x0 + x, y0 + y, color * 0.3f, std::exp(-d / 13.0f) * 0.6f);
							lit.Blend(x0 + x, y0 + y, color * 0.75f, in);
							lit.Blend(x0 + x, y0 + y, glm::mix(color, glm::vec3(1.0f), 0.45f), edge);
							off.Blend(x0 + x, y0 + y, color * 0.35f, in);
						}
					}

					const TextureImage dark = off.ToImage();
					const TextureImage glow = lit.ToImage();
					MaterialSpec spec;
					spec.Name = name;
					spec.Color = &dark;
					spec.Emissive = &glow;
					spec.EmissiveFactor = glm::vec3(5.0f);
					spec.Roughness = 0.4f;
					return Engine::Procedural::PrepareMaterial(spec);
				});
			Panel(g.Uv(key), centre, right, up, halfRight, halfUp);
			g.NoShadow.push_back(key);
			const glm::vec3 out = glm::normalize(glm::cross(right, up));
			FlatMesh& props = g.Flat("Props:signs");
			props.Box(centre - out * 0.22f, { halfRight + 0.15f, halfUp + 0.15f, 0.2f }, glm::mat3(right, up, out), Black);
		}

		void Billboard(Ground& g, const glm::vec3& centre, float yaw, float half, int view)
		{
			const glm::mat3 turn = Yaw(yaw);
			ScreenSpot screen;
			screen.Centre = centre;
			screen.Right = turn[0];
			screen.HalfWidth = half;
			screen.HalfHeight = half * 9.0f / 16.0f;
			screen.View = view;
			g.Screens.push_back(screen);
			FlatMesh& props = g.Flat("Props:signs");
			const float h = screen.HalfHeight;
			props.Box(centre - turn[2] * 0.5f, { half + 0.4f, h + 0.4f, 0.42f }, turn, Black);

			for (const float s : { -1.0f, 1.0f })
			{
				props.Box(centre + turn[0] * (s * (half + 0.25f)), { 0.2f, h + 0.45f, 0.16f }, turn, SteelDark);
				props.Box(centre + turn[1] * (s * (h + 0.25f)), { half + 0.45f, 0.2f, 0.16f }, turn, SteelDark);
				Neon(g, { centre + turn * glm::vec3(-half - 0.5f, s * (h + 0.62f), 0.05f), centre + turn * glm::vec3(half + 0.5f, s * (h + 0.62f), 0.05f) }, 0.07f, view == 0 ? GlowPink : view == 1 ? GlowCyan : GlowViolet);
			}
		}

		// Scaffold stands: tubes underneath, planks to stand on.
		void Scaffold(Ground& g, const glm::vec3& a, const glm::vec3& b, const glm::vec2& facing, int rows, float lift)
		{
			constexpr float Depth = 0.82f;
			constexpr float Rise = 0.44f;
			const glm::vec3 front(facing.x, 0, facing.y);
			const glm::vec3 along = glm::normalize(b - a);
			const float yaw = std::atan2(-along.z, along.x);
			const float length = glm::length(b - a);
			FlatMesh& props = g.Flat("Props:scaffold" + std::to_string(static_cast<int>(facing.x)));

			for (int r = 0; r < rows; ++r)
			{
				const float y = lift + Rise * static_cast<float>(r);
				const glm::vec3 row = a - front * (Depth * (static_cast<float>(r) + 0.5f)) + glm::vec3(0, y, 0);
				g.Uv("Planks").Box(row + along * (length * 0.5f) - glm::vec3(0, 0.03f, 0), { length * 0.5f, 0.03f, Depth * 0.43f }, Yaw(yaw), 1.8f);
				Tube(props, row + front * Depth * 0.45f - glm::vec3(0, 0.09f, 0), row + front * Depth * 0.45f + along * length - glm::vec3(0, 0.09f, 0), 0.03f, 8, SteelBright);
				g.Row(row + along * 0.35f, row + along * (length - 0.35f), facing, 0.88f);
			}

			const int bays = std::max(static_cast<int>(length / 2.6f), 1);

			for (int k = 0; k <= bays; ++k)
			{
				const glm::vec3 at = a + along * (length * static_cast<float>(k) / static_cast<float>(bays));
				const auto top = [&](int r) { return at - front * (Depth * static_cast<float>(r)) + glm::vec3(0, lift + Rise * (static_cast<float>(r) - 0.5f) - 0.06f, 0); };

				for (int r = 0; r <= rows; r += 2)
				{
					const glm::vec3 p = top(r);
					Tube(props, { p.x, 0, p.z }, r + 2 > rows ? p + glm::vec3(0, 1.5f, 0) : p, 0.028f, 8, Steel);
					props.Box({ p.x, 0.02f, p.z }, { 0.09f, 0.02f, 0.09f }, glm::mat3(1.0f), SteelDark);

					if (r + 2 <= rows && r > 0)
					{
						const glm::vec3 q = top(r + 2);
						Tube(props, { p.x, 0.12f, p.z }, { q.x, q.y - 0.3f, q.z }, 0.022f, 6, Steel, false);
					}
				}

				Tube(props, top(0), top(rows), 0.03f, 8, Steel);
			}

			const glm::vec3 back = a - front * (Depth * static_cast<float>(rows)) + glm::vec3(0, lift + Rise * (static_cast<float>(rows) - 0.5f), 0);
			Rail(props, back, back + along * length, 1.2f, 2.6f, SteelBright);
		}

		void RoofGear(Ground& g, const glm::vec3& at, float yaw, int kind)
		{
			FlatMesh& props = g.Flat("Props:gear");
			const glm::mat3 turn = Yaw(yaw);

			if (kind == 0)
			{
				// Air handling: a louvred box, two fans on top.
				props.Box(at + glm::vec3(0, 0.95f, 0), { 1.7f, 0.8f, 1.0f }, turn, Steel);
				props.Box(at + glm::vec3(0, 0.08f, 0), { 1.6f, 0.08f, 0.9f }, turn, SteelDark);

				for (int k = 0; k < 9; ++k)
				{
					props.Box(at + turn * glm::vec3(0, 0.35f + 0.13f * static_cast<float>(k), 1.02f), { 1.5f, 0.045f, 0.03f }, turn, SteelDark);
				}

				for (const float x : { -0.8f, 0.8f })
				{
					props.Cylinder(at + turn * glm::vec3(x, 1.85f, 0), { 0, 1, 0 }, 0.62f, 0.12f, 24, SteelDark, Black, true);
				}

				g.Fumes.push_back({ Fume::Steam, at + glm::vec3(0, 2.0f, 0), { 0.2f, 1, 0 }, 0.7f });
				return;
			}

			// The water tank every old roof keeps.
			FlatMesh tank;
			tank.Lathe({ { 0.0f, 3.0f }, { 2.0f, 3.0f }, { 2.05f, 6.6f }, { 2.25f, 6.6f }, { 0.0f, 8.2f } }, 26, WoodDark);

			for (const float y : { 3.4f, 4.3f, 5.2f, 6.1f })
			{
				tank.Cylinder({ 0, y, 0 }, { 0, 1, 0 }, 2.065f, 0.04f, 26, Rust, Rust, true);
			}

			tank.SmoothNormals(30.0f);
			props.Append(tank, glm::translate(glm::mat4(1.0f), at));

			for (int k = 0; k < 4; ++k)
			{
				const float a = (static_cast<float>(k) + 0.5f) * 0.5f * Pi;
				const glm::vec3 leg(1.5f * std::cos(a), 0, 1.5f * std::sin(a));
				const glm::vec3 next(1.5f * std::cos(a + 0.5f * Pi), 0, 1.5f * std::sin(a + 0.5f * Pi));
				Bar(props, at + leg, at + leg + glm::vec3(0, 3.0f, 0), 0.09f, RustDark);
				Bar(props, at + leg + glm::vec3(0, 0.4f, 0), at + next + glm::vec3(0, 2.8f, 0), 0.04f, RustDark);
			}
		}

		void Helicopter(Ground& g, float radius)
		{
			const glm::vec3 round(0.0f, 31.0f, -12.0f);
			Mover body;
			body.Name = "Helicopter";
			body.Material = "Props";
			FlatMesh& m = body.Flat;
			std::vector<std::vector<glm::vec3>> rings;

			for (const auto& [z, r, y] : { std::array{ -2.3f, 0.12f, -0.25f }, std::array{ -2.0f, 0.55f, -0.12f }, std::array{ -1.2f, 0.95f, 0.0f }, std::array{ 0.2f, 1.05f, 0.05f }, std::array{ 1.3f, 0.8f, 0.2f }, std::array{ 2.2f, 0.32f, 0.45f }, std::array{ 5.6f, 0.13f, 0.65f } })
			{
				std::vector<glm::vec3> ring;

				for (int k = 0; k < 18; ++k)
				{
					const float a = static_cast<float>(k) / 18.0f * 2.0f * Pi;
					ring.push_back({ std::cos(a) * r * 0.86f, y + std::sin(a) * r, z });
				}

				rings.push_back(std::move(ring));
			}

			m.Loft(rings, Black, true, true);
			m.SmoothNormals(50.0f);
			m.Box({ 0, 1.25f, 5.55f }, { 0.05f, 0.75f, 0.32f }, glm::mat3(1.0f), Orange);
			m.Cylinder({ 0, 1.25f, 0.2f }, { 0, 1, 0 }, 0.12f, 0.35f, 12, Steel, Steel, true);

			for (const float x : { -0.85f, 0.85f })
			{
				Tube(m, { x, -1.4f, -1.7f }, { x, -1.4f, 1.4f }, 0.05f, 8, Steel);
				Tube(m, { x, -1.4f, -0.8f }, { x * 0.6f, -0.8f, -0.7f }, 0.04f, 6, Steel);
				Tube(m, { x, -1.4f, 0.7f }, { x * 0.6f, -0.8f, 0.6f }, 0.04f, 6, Steel);
			}

			body.Moves = { GroundMotion::Helicopter, 0.0f, radius };
			body.Rest.At = round;
			g.Movers.push_back(std::move(body));
			Mover rotor;
			rotor.Name = "Rotor";
			rotor.Material = "Props";
			rotor.Shadows = false;

			for (int k = 0; k < 4; ++k)
			{
				rotor.Flat.Box(Yaw(0.5f * Pi * static_cast<float>(k)) * glm::vec3(2.3f, 0, 0), { 2.2f, 0.02f, 0.12f }, Yaw(0.5f * Pi * static_cast<float>(k)), SteelDark);
			}

			rotor.Moves = { GroundMotion::Rotor, 0.0f, radius };
			rotor.Rest.At = round + glm::vec3(0, 1.65f, 0);
			g.Movers.push_back(std::move(rotor));
			// The searchlight follows the ball.
			Mover light;
			light.Name = "Searchlight";
			light.Material = "Glows";
			light.Shadows = false;
			light.Flat.Cylinder({ 0, 0, 0 }, { 0, 0, 1 }, 0.2f, 0.06f, 16, GlowWhite, GlowWhite, true);
			light.Moves = { GroundMotion::Searchlight, 0.0f, radius };
			light.Rest.At = round - glm::vec3(0, 1.3f, 0);
			Lamp beam;
			beam.Direction = { 0, 0, -1 };
			beam.Color = { 0.86f, 0.93f, 1.0f };
			beam.Intensity = 2600.0f;
			beam.Range = 90.0f;
			beam.Cone = 0.075f;
			beam.NightOnly = true;
			light.Lamps.push_back(beam);
			g.Movers.push_back(std::move(light));
		}

		// One street seen from above: the way itself, and cars that are only their lamps.
		void Traffic(Ground& g, const glm::vec3& middle, const glm::vec3& along, float half, float speed)
		{
			constexpr float Gap = 46.0f;
			const glm::vec3 right(along.z, 0.0f, -along.x);

			for (const float way : { -1.0f, 1.0f })
			{
				Mover cars;
				cars.Name = "Traffic";
				cars.Material = "Glows";
				cars.Shadows = false;

				for (float s = -half; s < half; s += Gap / 4.0f)
				{
					const int k = static_cast<int>(std::round((s + half) / (Gap / 4.0f))) % 4; // Repeats every Gap.
					const glm::vec3 at = along * (s + 5.0f * Hash(k, 1, 7u)) + right * (way * (4.0f + 3.6f * static_cast<float>(k % 2)));

					for (const float w : { -0.7f, 0.7f })
					{
						cars.Flat.Box(at + along * (way * 2.2f) + right * w + glm::vec3(0, 0.7f, 0), { 0.35f, 0.3f, 0.35f }, glm::mat3(1.0f), GlowWhite);
						cars.Flat.Box(at - along * (way * 2.2f) + right * w + glm::vec3(0, 0.8f, 0), { 0.32f, 0.26f, 0.32f }, glm::mat3(1.0f), GlowRed);
					}
				}

				// Its own +X is the way it drives.
				const glm::quat turn = glm::angleAxis(std::atan2(-along.z * way, along.x * way), glm::vec3(0, 1, 0));
				cars.Flat.Transform(glm::mat4_cast(glm::conjugate(turn)));
				cars.Moves = { GroundMotion::Traffic, 0.0f, Gap, speed };
				cars.Rest = { middle, turn };
				g.Movers.push_back(std::move(cars));
			}

			// Lamps down both kerbs.
			for (float s = -half; s < half; s += 26.0f)
			{
				for (const float w : { -11.0f, 11.0f })
				{
					g.Flat("Glows:street").Box(middle + along * s + right * w + glm::vec3(0, 8.0f, 0), { 0.8f, 0.25f, 0.8f }, glm::mat3(1.0f), GlowSodium);
				}
			}
		}

	} // namespace

	void BuildRooftop(Ground& g)
	{
		const float hl = g.P.HalfLength;
		const float hw = g.P.HalfWidth;
		AddFacades(g, { 0.36f, 0.35f, 0.42f }, 0.55f, 2.6f);
		g.Material("Roofing",
			[](const std::string& name)
			{
				// Felt in strips, mopped down, ballast left in the corners.
				Picture felt(1024, 1024, glm::vec3(0.2f));
				felt.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 1024.0f;
						const float v = static_cast<float>(y) / 1024.0f;
						const float large = TileFbm(u, v, 4, 5, 3u);
						c = glm::mix(glm::vec3(0.15f, 0.15f, 0.165f), glm::vec3(0.27f, 0.265f, 0.27f), large) * (0.82f + 0.36f * TileFbm(u, v, 120, 2, 4u));
						const float strip = std::abs(glm::fract(v * 6.0f) - 0.02f) * 1024.0f / 6.0f;
						c *= 1.0f - 0.55f * (1.0f - glm::smoothstep(1.0f, 5.0f, strip));
						const float lap = std::abs(glm::fract(u * 2.0f + 0.37f * std::floor(v * 6.0f)) - 0.5f) * 512.0f;
						c *= 1.0f - 0.45f * (1.0f - glm::smoothstep(1.0f, 4.0f, lap));
						c = glm::mix(c, glm::vec3(0.36f, 0.35f, 0.33f), 0.5f * glm::smoothstep(0.6f, 0.75f, TileFbm(u, v, 8, 4, 9u)));
					});
				return FromPicture(name, felt.ToImage(), 1.3f, 0.82f, 0.35f);
			});
		g.Material("Planks", [](const std::string& name) { return FromPicture(name, Engine::Procedural::MakePlankTexture({ 0.66f, 0.63f, 0.58f }, 25u), 1.2f, 0.7f, 0.2f); });
		g.Snowy.insert(g.Snowy.end(), { "Roofing", "Planks" });

		// The roof the cage stands on, with room behind the camera's back too.
		const float x1 = hl + 19.0f;
		const float z0 = -(hw + 19.0f);
		const float z1 = hw + 24.0f;
		Surround(g, "Roofing", -x1, x1, z0, z1, 6.0f);
		FlatMesh& gear = g.Flat("Props:gear");
		const auto parapet = [&](const glm::vec3& a, const glm::vec3& b)
		{
			const glm::vec3 along = glm::normalize(b - a);
			const float half = glm::length(b - a) * 0.5f;
			gear.Box((a + b) * 0.5f + glm::vec3(0, 0.45f, 0), { half + 0.25f, 0.45f, 0.25f }, Engine::Procedural::Basis(along, { 0, 1, 0 }), Concrete);
			gear.Box((a + b) * 0.5f + glm::vec3(0, 0.94f, 0), { half + 0.32f, 0.05f, 0.33f }, Engine::Procedural::Basis(along, { 0, 1, 0 }), ConcreteDark);
		};
		parapet({ -x1, 0, z0 }, { x1, 0, z0 });
		parapet({ -x1, 0, z1 }, { x1, 0, z1 });
		parapet({ -x1, 0, z0 }, { -x1, 0, z1 });
		parapet({ x1, 0, z0 }, { x1, 0, z1 });
		// Its own building down to the street.
		const glm::vec3 own(0, Street, (z0 + z1) * 0.5f);
		{
			UvMesh& mesh = g.Uv("Facade:own");
			const std::size_t before = mesh.Vertices().size();
			(void)before;
			const glm::vec2 origin = Engine::Procedural::FacadeOrigin(0);
			const glm::vec2 span = Engine::Procedural::FacadeSpan();

			for (int side = 0; side < 4; ++side)
			{
				const glm::mat3 face = Yaw(0.5f * Pi * static_cast<float>(side));
				const float w = side % 2 ? (z1 - z0) * 0.5f : x1;
				const float d = side % 2 ? x1 : (z1 - z0) * 0.5f;

				for (float x = -w; x < w - 0.1f; x += Engine::Procedural::FacadeTileWidth)
				{
					for (float y = 0.0f; y > Street; y -= Engine::Procedural::FacadeTileHeight)
					{
						const float to = std::min(x + Engine::Procedural::FacadeTileWidth, w);
						const float u = (to - x) / Engine::Procedural::FacadeTileWidth;
						const glm::vec3 base = own - glm::vec3(0, Street, 0);
						const float low = y - Engine::Procedural::FacadeTileHeight;
						mesh.Quad(base + face * glm::vec3(x, low, d), base + face * glm::vec3(to, low, d), base + face * glm::vec3(to, y, d), base + face * glm::vec3(x, y, d), origin + span * glm::vec2(0.004f, 0.996f), origin + span * glm::vec2(u * 0.996f, 0.996f),
							origin + span * glm::vec2(u * 0.996f, 0.004f), origin + span * 0.004f);
					}
				}
			}
		}

		// Stands.
		const float far = -(hw + FarClear);
		const float wide = hl + 5.0f;
		const float end = hl + EndClear;
		Scaffold(g, { -wide, 0, far }, { wide, 0, far }, { 0, 1 }, 9, 0.35f);
		Scaffold(g, { -end, 0, hw - 2.0f }, { -end, 0, -hw - 1.0f }, { 1, 0 }, 6, 0.35f);
		Scaffold(g, { end, 0, -hw - 1.0f }, { end, 0, hw - 2.0f }, { -1, 0 }, 6, 0.35f);
		NearTerrace(g, "Planks", 3.6f, hl + 6.0f, 6, 1.8f, 0.82f);

		for (const float side : { -1.0f, 1.0f })
		{
			RoofGear(g, { side * (hl + 15.0f), 0, -hw - 12.5f }, side, 1);
			RoofGear(g, { side * (hl + 14.5f), 0, hw + 7.0f }, 0.5f * Pi, 0);
			RoofGear(g, { side * (hl + 14.5f), 0, hw + 12.0f }, 0.5f * Pi, 0);
			RoofGear(g, { side * hl * 0.6f, 0, hw + 20.0f }, 0.0f, 0);
			// A stair head, its door lamp on.
			const glm::vec3 hut(side * (hl + 14.0f), 0, hw + 18.5f);
			gear.Box(hut + glm::vec3(0, 1.4f, 0), { 1.8f, 1.4f, 2.2f }, glm::mat3(1.0f), Brick);
			gear.Box(hut + glm::vec3(0, 2.88f, 0), { 2.0f, 0.09f, 2.4f }, glm::mat3(1.0f), ConcreteDark);
			gear.Box(hut + glm::vec3(-side * 1.82f, 1.05f, 0), { 0.03f, 1.05f, 0.5f }, glm::mat3(1.0f), Red);
			g.Flat("Glows:gear").Box(hut + glm::vec3(-side * 1.86f, 2.35f, 0), { 0.07f, 0.09f, 0.2f }, glm::mat3(1.0f), GlowWarm);
			Lamp door;
			door.Position = hut + glm::vec3(-side * 2.2f, 2.3f, 0);
			door.Color = { 1.0f, 0.74f, 0.44f };
			door.Intensity = 22.0f;
			door.Range = 9.0f;
			door.NightOnly = true;
			g.Lamps.push_back(door);
		}

		for (const Flood& flood : StadiumFloods(g.Stadium, g.P))
		{
			const glm::vec3 ahead = glm::normalize(flood.Target - flood.Position);
			const glm::vec3 foot(flood.Position.x - ahead.x * 1.1f, 0.0f, flood.Position.z - ahead.z * 1.1f);
			FlatMesh& props = g.Flat("Props:masts");
			Tube(props, foot, { foot.x, flood.Position.y + 1.2f, foot.z }, 0.2f, 18, SteelDark);
			props.Box(foot + glm::vec3(0, 0.2f, 0), { 0.7f, 0.2f, 0.7f }, glm::mat3(1.0f), ConcreteDark);
			FloodBank(props, g.Uv("Flood"), flood);
		}

		// The cage itself glows: tubes of light round its top on the far side and the ends.
		{
			const float y = g.P.RoofHeight + 0.14f;
			const float r = MakePitch({}).CornerRadius; // This one may be built without walls.

			for (const float side : { -1.0f, 1.0f })
			{
				std::vector<glm::vec3> line{ { 0.0f, y, -hw - 0.1f } };

				for (int k = 0; k <= 8; ++k)
				{
					const float a = 0.5f * Pi * static_cast<float>(k) / 8.0f;
					line.push_back({ side * (hl - r + (r + 0.1f) * std::sin(a)), y, -(hw - r + (r + 0.1f) * std::cos(a)) });
				}

				line.push_back({ side * (hl + 0.1f), y, hw - r - 5.0f });
				Neon(g, line, 0.055f, side < 0.0f ? GlowPink : GlowCyan, "Glows:cage");

				for (const float t : { 0.25f, 0.75f })
				{
					Lamp tube;
					tube.Position = { side * hl * t, y - 0.3f, -hw + 0.5f };
					tube.Color = side < 0.0f ? glm::vec3(1.0f, 0.2f, 0.62f) : glm::vec3(0.2f, 0.85f, 1.0f);
					tube.Intensity = 38.0f;
					tube.Range = 13.0f;
					tube.NightOnly = true;
					tube.Caged = true;
					g.Lamps.push_back(tube);
				}
			}
		}

		// The towers. Nearest on the far side, taller behind, and a ring right round.
		struct Block
		{
			float X;
			float Z;
			float HalfX;
			float HalfZ;
			float Top;
			int Style;
		};
		const float fx = hl + 19.0f;
		const float fz = -(hw + 19.0f);
		const std::array<Block, 9> blocks{ {
			{ -0.62f * fx, fz - 36.0f, 14.0f, 13.0f, 34.0f, 0 },
			{ 0.05f * fx, fz - 44.0f, 13.0f, 14.0f, 26.0f, 4 },
			{ 0.78f * fx, fz - 33.0f, 13.0f, 11.0f, 42.0f, 0 },
			{ -fx - 33.0f, fz - 4.0f, 12.0f, 14.0f, 30.0f, 0 },
			{ fx + 34.0f, fz + 2.0f, 13.0f, 13.0f, 24.0f, 6 },
			{ -fx - 36.0f, 0.62f * hw, 13.0f, 14.0f, 46.0f, 4 },
			{ fx + 38.0f, 0.9f * hw, 14.0f, 15.0f, 38.0f, 0 },
			{ -1.6f * fx, fz - 66.0f, 16.0f, 14.0f, 66.0f, 0 },
			{ 1.55f * fx, fz - 70.0f, 15.0f, 15.0f, 74.0f, 4 },
		} };

		for (const Block& b : blocks)
		{
			Tower(g, b.Z < fz - 20.0f ? "Facade:far" : b.X < 0.0f ? "Facade:left" : "Facade:right", { b.X, Street, b.Z }, { b.HalfX, b.HalfZ }, b.Top - Street, b.Style);
			// Its edges drawn in light.
			const int glow = std::array<int, 5>{ GlowCyan, GlowPink, GlowViolet, GlowBlue, GlowSodium }[static_cast<std::size_t>(g.Pick(5))];
			const float top = Street + std::round((b.Top - Street) / Engine::Procedural::FacadeFloor) * Engine::Procedural::FacadeFloor;

			for (const float sx : { -1.0f, 1.0f })
			{
				const float z = b.Z + b.HalfZ + 0.12f;
				Neon(g, { { b.X + sx * (b.HalfX + 0.12f), top - 58.0f, z }, { b.X + sx * (b.HalfX + 0.12f), top + 1.3f, z } }, 0.14f, glow);
			}

			Neon(g, { { b.X - b.HalfX, top + 1.35f, b.Z + b.HalfZ + 0.12f }, { b.X + b.HalfX, top + 1.35f, b.Z + b.HalfZ + 0.12f } }, 0.14f, glow);
			FlatMesh& props = g.Flat("Props:roofs");
			Truss(props, { b.X, top, b.Z }, { b.X, top + 11.0f, b.Z }, 0.4f, 1.6f, 0.06f, Red, { 1, 0, 0 });
			g.Flat("Glows:neon").Cylinder({ b.X, top + 11.3f, b.Z }, { 0, 1, 0 }, 0.2f, 0.25f, 12, GlowRed, GlowRed, true);
		}

		// Billboards on the three nearest, and one each side.
		const auto face = [&](const Block& b) { return b.Z + b.HalfZ + 1.0f; };
		Billboard(g, { blocks[0].X + 1.0f, 17.0f, face(blocks[0]) }, 0.0f, 12.0f, 1);
		Billboard(g, { blocks[1].X, 15.0f, face(blocks[1]) }, 0.0f, 10.5f, 0);
		Billboard(g, { blocks[2].X - 0.5f, 20.0f, face(blocks[2]) }, 0.0f, 11.5f, 2);
		Billboard(g, { blocks[3].X + blocks[3].HalfX + 1.0f, 14.0f, blocks[3].Z }, 0.5f * Pi, 11.0f, 0);
		Billboard(g, { blocks[4].X - blocks[4].HalfX - 1.0f, 12.0f, blocks[4].Z }, -0.5f * Pi, 11.0f, 1);
		Sign(g, "SignA", "NOODLE BAR", { blocks[2].X - 0.5f, 31.5f, face(blocks[2]) - 0.7f }, { 1, 0, 0 }, { 0, 1, 0 }, 9.0f, 1.9f, { 1.0f, 0.3f, 0.2f });
		Sign(g, "SignB", "HOTEL ZENITH", { blocks[0].X, 28.5f, face(blocks[0]) - 0.7f }, { 1, 0, 0 }, { 0, 1, 0 }, 11.0f, 1.8f, { 0.25f, 0.85f, 1.0f });
		Sign(g, "SignC", "OPEN ALL NIGHT", { blocks[1].X, 6.2f, face(blocks[1]) - 0.7f }, { 1, 0, 0 }, { 0, 1, 0 }, 9.0f, 1.3f, { 1.0f, 0.2f, 0.7f });

		// Colour off the signs on the roof and the stands.
		for (const auto& [at, color] : { std::pair{ glm::vec3(-hl * 0.8f, 7.0f, far - 9.5f), glm::vec3(0.4f, 0.75f, 1.0f) }, std::pair{ glm::vec3(0.0f, 7.0f, far - 9.5f), glm::vec3(0.95f, 0.3f, 0.8f) }, std::pair{ glm::vec3(hl * 0.8f, 7.0f, far - 9.5f), glm::vec3(0.62f, 0.45f, 1.0f) } })
		{
			Lamp glow;
			glow.Position = at;
			glow.Color = color;
			glow.Intensity = 90.0f;
			glow.Range = 19.0f;
			glow.Screen = true;
			g.Lamps.push_back(glow);
		}

		// The city: a ring of towers, streets between.
		for (int k = 0; k < 46; ++k)
		{
			const float t = (static_cast<float>(k) + 0.5f) / 46.0f * 2.0f * Pi;
			const float r = 175.0f + 95.0f * static_cast<float>(k % 3) * 0.6f + 20.0f * Hash(k, 5, 3u);
			const glm::vec3 foot(std::cos(t) * r, Street, std::sin(t) * r);
			// Behind the camera they stay lower, further off.
			const float top = std::sin(t) > 0.3f ? g.Random(-30.0f, 22.0f) : g.Random(-20.0f, 78.0f);
			Tower(g, "Facade:ring" + std::to_string(k * 4 / 46), foot, { g.Random(12.0f, 20.0f), g.Random(12.0f, 20.0f) }, top - Street, std::array{ 0, 4, 0, 6, 1 }[static_cast<std::size_t>(g.Pick(5))], std::round(g.Random(0.0f, 1.0f)) * 0.2f);
		}

		g.Material("Street", [](const std::string& name) { return Engine::Procedural::PrepareColorMaterial(name, { 0.022f, 0.022f, 0.027f }, 0.0f, 0.7f); });
		Floor(g.Uv("Street"), -420.0f, 420.0f, -420.0f, 420.0f, Street, 20.0f, 140.0f);
		Traffic(g, { 0, Street, fz - 17.0f }, { 1, 0, 0 }, 260.0f, 13.0f);
		Traffic(g, { -fx - 15.0f, Street, 0 }, { 0, 0, 1 }, 260.0f, 11.0f);
		Traffic(g, { fx + 15.0f, Street, 0 }, { 0, 0, 1 }, 260.0f, 12.0f);
		g.NoShadow.insert(g.NoShadow.end(), { "Facade", "Street" });
		Helicopter(g, hl + 38.0f);

		for (int k = 0; k < 9; ++k)
		{
			const int r = 1 + k % 8;
			g.Flags.push_back({ g.Random(-wide, wide) * 0.93f, 0.35f + 0.44f * static_cast<float>(r), far - 0.82f * (static_cast<float>(r) + 0.5f), 0.0f });
		}
	}

} // namespace SuperStrikers::Grounds
