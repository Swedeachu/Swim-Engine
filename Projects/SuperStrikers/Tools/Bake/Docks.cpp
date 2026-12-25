#include "Tools/Bake/Kit.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>

// PIER NINE: a slab of wet concrete out in the harbour. Containers for stands, gantry cranes over
// either end, and a freighter that will not sail again with the match thrown on its hull.
namespace SuperStrikers::Grounds
{

	namespace
	{

		constexpr float BoxHigh = 2.59f;
		constexpr float BoxDeep = 2.44f;
		constexpr std::array<int, 8> BoxColors{ Rust, Blue, Teal, Red, Orange, Green, White, RustDark };

		// A shipping container along x, standing on y 0: pressed ribs, corner posts, doors at one end.
		FlatMesh Container(float length, int color)
		{
			FlatMesh box;
			const float hx = length * 0.5f;
			const float hz = BoxDeep * 0.5f;
			constexpr float Rail = 0.12f;

			for (const float x : { -1.0f, 1.0f })
			{
				for (const float z : { -1.0f, 1.0f })
				{
					box.Box({ x * (hx - 0.08f), BoxHigh * 0.5f, z * (hz - 0.08f) }, { 0.08f, BoxHigh * 0.5f, 0.08f }, glm::mat3(1.0f), color);
				}
			}

			for (const float z : { -1.0f, 1.0f })
			{
				box.Box({ 0, Rail * 0.5f, z * (hz - 0.05f) }, { hx - 0.16f, Rail * 0.5f, 0.05f }, glm::mat3(1.0f), color);
				box.Box({ 0, BoxHigh - Rail * 0.5f, z * (hz - 0.05f) }, { hx - 0.16f, Rail * 0.5f, 0.05f }, glm::mat3(1.0f), color);
				// The ribs: flat, slope, flat, slope.
				const float from = -hx + 0.16f;
				const float to = hx - 0.16f;
				const int ribs = static_cast<int>(std::round((to - from) / 0.28f));
				const float pitch = (to - from) / static_cast<float>(ribs);
				const glm::vec3 out(0, 0, z);
				const auto wall = [&](float x0, float z0, float x1, float z1)
				{
					box.Quad({ x0, Rail, z0 }, { x1, Rail, z1 }, { x1, BoxHigh - Rail, z1 }, { x0, BoxHigh - Rail, z0 }, color, &out);
				};

				for (int k = 0; k < ribs; ++k)
				{
					const float x = from + pitch * static_cast<float>(k);
					const float outer = z * (hz - 0.03f);
					const float inner = z * (hz - 0.066f);
					wall(x, outer, x + pitch * 0.26f, outer);
					wall(x + pitch * 0.26f, outer, x + pitch * 0.5f, inner);
					wall(x + pitch * 0.5f, inner, x + pitch * 0.76f, inner);
					wall(x + pitch * 0.76f, inner, x + pitch, outer);
				}
			}

			const glm::vec3 up(0, 1, 0);
			box.Quad({ -hx, BoxHigh - 0.02f, -hz + 0.1f }, { hx, BoxHigh - 0.02f, -hz + 0.1f }, { hx, BoxHigh - 0.02f, hz - 0.1f }, { -hx, BoxHigh - 0.02f, hz - 0.1f }, color, &up);

			// Doors one end, a plain wall the other.
			for (const float z : { -0.5f, 0.5f })
			{
				box.Box({ hx - 0.06f, BoxHigh * 0.5f, z * (hz - 0.18f) * 1.02f }, { 0.03f, BoxHigh * 0.5f - Rail, (hz - 0.18f) * 0.5f }, glm::mat3(1.0f), color);

				for (const float bar : { -0.24f, 0.24f })
				{
					Tube(box, { hx - 0.01f, 0.1f, z * hz + bar }, { hx - 0.01f, BoxHigh - 0.1f, z * hz + bar }, 0.018f, 6, SteelBright, false);
				}
			}

			box.Box({ -hx + 0.06f, BoxHigh * 0.5f, 0 }, { 0.03f, BoxHigh * 0.5f - Rail, hz - 0.16f }, glm::mat3(1.0f), color);
			return box;
		}

		glm::mat4 Place(const glm::vec3& at, float yaw = 0.0f) { return glm::rotate(glm::translate(glm::mat4(1.0f), at), yaw, glm::vec3(0, 1, 0)); }

		void PlaceBox(Ground& g, const glm::vec3& at, float yaw, bool large, bool shadows = true)
		{
			g.Instances.push_back({ (large ? "BoxL" : "BoxS") + std::to_string(g.Pick(static_cast<int>(BoxColors.size()))), "Props", Place(at, yaw + (g.Pick(2) ? Pi : 0.0f)), shadows });
		}

		// Containers end to end, `levels` of them stepped back, people on every roof.
		void BoxTerrace(Ground& g, const glm::vec3& a, const glm::vec3& b, const glm::vec2& facing, int levels)
		{
			const glm::vec3 front(facing.x, 0, facing.y);
			const glm::vec3 along = glm::normalize(b - a);
			const float yaw = std::atan2(-along.z, along.x);
			const float length = glm::length(b - a);
			const int boxes = std::max(static_cast<int>(length / 6.2f), 1);
			const float step = length / static_cast<float>(boxes);

			for (int level = 0; level < levels; ++level)
			{
				const glm::vec3 row = a - front * (BoxDeep * 1.04f * (static_cast<float>(level) + 0.5f));

				for (int k = 0; k < boxes; ++k)
				{
					for (int y = level; y >= 0; --y)
					{
						// Those behind are seen from the ends only.
						if (y == level || k == 0 || k == boxes - 1)
						{
							PlaceBox(g, row + along * (step * (static_cast<float>(k) + 0.5f)) + glm::vec3(0, BoxHigh * static_cast<float>(y), 0) + front * g.Random(-0.04f, 0.04f), yaw + g.Random(-0.006f, 0.006f), false);
						}
					}
				}

				// Pallets and planks to raise the ones behind.
				const float top = BoxHigh * static_cast<float>(level + 1);

				for (int r = 0; r < 3; ++r)
				{
					const float lift = 0.32f * static_cast<float>(r) + 0.02f;
					const float d = 0.72f - 0.78f * static_cast<float>(r);

					if (r > 0)
					{
						g.Uv("Planks").Box(row + along * (length * 0.5f) + front * d + glm::vec3(0, top + lift * 0.5f, 0), { length * 0.5f - 0.3f, lift * 0.5f, 0.36f }, Yaw(yaw), 1.7f);
					}

					const glm::vec3 feet = row + front * d + glm::vec3(0, top + lift, 0);
					g.Row(feet + along * 0.5f, feet + along * (length - 0.5f), facing, 0.86f);
				}

				Rail(g.Flat("Props:rails"), row + front * 1.12f + glm::vec3(0, top, 0) + along * 0.2f, row + front * 1.12f + glm::vec3(0, top, 0) + along * (length - 0.2f), 0.85f, 2.0f, Yellow);
			}
		}

		// The freighter, its flank to the pitch at z = `side`; bow to the right.
		void Freighter(Ground& g, float side, float half, float deck)
		{
			g.Material("Hull",
				[](const std::string& name)
				{
					Picture hull(2048, 1024, glm::vec3(0.12f, 0.17f, 0.21f));
					hull.Each(
						[](int px, int py, glm::vec3& c, float&)
						{
							const float x = static_cast<float>(px) / 256.0f; // One unit is 3 m.
							const float y = static_cast<float>(py) / 256.0f;
							const float large = Fbm(x * 0.8f, y * 0.8f, 5, 3u);
							const float runs = Fbm(x * 14.0f, y * 0.9f, 4, 5u);
							const float fine = Fbm(x * 9.0f, y * 9.0f, 4, 7u);
							// Red below the waterline's old mark, black band over it.
							c = y > 3.35f ? glm::vec3(0.36f, 0.12f, 0.08f) : c;
							c *= 0.75f + 0.5f * fine;
							const float rust = glm::smoothstep(0.5f, 0.68f, 0.5f * large + 0.5f * runs + 0.05f * y);
							const glm::vec3 oxide = glm::mix(glm::vec3(0.4f, 0.2f, 0.09f), glm::vec3(0.2f, 0.1f, 0.06f), fine);
							c = glm::mix(c, oxide, rust * 0.92f);
							// Plates, 6 m by 2: welds, a frame pressing through behind.
							const float seamX = std::abs(glm::fract(x / 2.0f) - 0.5f) * 2.0f;
							const float seamY = std::abs(glm::fract(y / 0.66f) - 0.5f) * 0.66f;
							const float weld = std::max(1.0f - glm::smoothstep(0.004f, 0.012f, 1.0f - seamX), 1.0f - glm::smoothstep(0.004f, 0.012f, 0.33f - seamY));
							c *= 1.0f - 0.4f * weld;
							c *= 0.93f + 0.09f * std::cos(x / 0.25f * 2.0f * Pi);
							const float salt = glm::smoothstep(0.62f, 0.8f, Fbm(x * 5.0f, y * 1.4f, 3, 15u)) * glm::smoothstep(2.2f, 3.6f, y);
							c = glm::mix(c, glm::vec3(0.6f, 0.6f, 0.57f), 0.4f * salt);
						});
					return FromPicture(name, hull.ToImage(), 1.2f, 0.62f, 0.3f);
				});
			UvMesh& hull = g.Uv("Hull");
			constexpr float Keel = -4.0f;
			constexpr int Rings = 12;
			const float beam = 11.0f;
			// Its plan at a share t of the length: full amidships, narrowing to the bow, a square stern.
			const auto depth = [&](float x, float h)
			{
				const float t = x / half;
				const float bow = glm::smoothstep(0.62f, 1.0f, t - 0.12f * (1.0f - h));
				const float stern = glm::smoothstep(0.9f, 1.0f, -t);
				return beam * (1.0f - bow * 0.985f) * (1.0f - 0.18f * stern) * (0.94f + 0.06f * h);
			};
			const auto sheer = [&](float x) { return deck + 3.4f * std::pow(std::max(x / half, 0.0f), 3.0f) + 1.2f * std::pow(std::max(-x / half, 0.0f), 4.0f); };
			const float middle = side - beam;
			constexpr int Along = 72;

			for (const float face : { 1.0f, -1.0f })
			{
				for (int i = 0; i < Along; ++i)
				{
					for (int k = 0; k < Rings; ++k)
					{
						const auto vertex = [&](int a, int b)
						{
							const float x = -half + 2.0f * half * static_cast<float>(a) / Along;
							const float h = static_cast<float>(b) / Rings;
							const auto point = [&](float px, float ph) { return glm::vec3(px + 2.6f * ph * glm::smoothstep(0.8f, 1.0f, px / half), glm::mix(Keel, sheer(px), ph), middle + face * depth(px, ph)); };
							const glm::vec3 p = point(x, h);
							const glm::vec3 dx = point(std::min(x + 0.4f, half), h) - point(x - 0.4f, h);
							const glm::vec3 dy = point(x, h + 0.02f) - point(x, h - 0.02f);
							glm::vec3 n = glm::normalize(glm::cross(dx, dy));
							n = n.z * face < 0.0f ? -n : n;
							return UvMesh::Vertex{ p, n, { x / 24.0f, (deck - p.y) / 12.0f * 0.72f } };
						};
						const UvMesh::Vertex a = vertex(i, k);
						const UvMesh::Vertex b = vertex(i + 1, k);
						const UvMesh::Vertex c = vertex(i + 1, k + 1);
						const UvMesh::Vertex d = vertex(i, k + 1);
						face > 0.0f ? hull.QuadSmooth(a, b, c, d) : hull.QuadSmooth(b, a, d, c);
					}
				}
			}

			FlatMesh& props = g.Flat("Props:ship");
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 astern(-1, 0, 0);
			props.Quad({ -half, Keel, middle - depth(-half, 0) }, { -half, Keel, middle + depth(-half, 0) }, { -half, sheer(-half), middle + depth(-half, 1) }, { -half, sheer(-half), middle - depth(-half, 1) }, RustDark, &astern);

			for (int i = 0; i < Along; ++i)
			{
				const float x0 = -half + 2.0f * half * static_cast<float>(i) / Along;
				const float x1 = -half + 2.0f * half * static_cast<float>(i + 1) / Along;
				const auto flare = [&](float x) { return x + 2.6f * glm::smoothstep(0.8f, 1.0f, x / half); };
				const glm::vec3 a(flare(x0), sheer(x0) - 1.0f, middle + depth(x0, 1) - 0.1f);
				const glm::vec3 b(flare(x1), sheer(x1) - 1.0f, middle + depth(x1, 1) - 0.1f);
				const glm::vec3 a2(a.x, a.y, 2.0f * middle - a.z);
				const glm::vec3 b2(b.x, b.y, 2.0f * middle - b.z);
				props.Quad(a, b, b2, a2, RustDark, &up);
				// The bulwark's cap.
				Bar(props, { a.x, sheer(x0), a.z + 0.1f }, { b.x, sheer(x1), b.z + 0.1f }, 0.09f, Rust);
				Bar(props, { a.x, sheer(x0), a2.z - 0.1f }, { b.x, sheer(x1), b2.z - 0.1f }, 0.09f, Rust);
			}

			// Containers left on deck, the house aft, funnel, masts.
			for (float x = -half * 0.5f; x < half * 0.7f; x += 12.6f)
			{
				for (int row = 0; row < 4; ++row)
				{
					for (int y = 0; y < 1 + g.Pick(4); ++y)
					{
						PlaceBox(g, { x + 3.0f, sheer(x) - 1.0f + BoxHigh * static_cast<float>(y), middle + 6.0f - 2.6f * static_cast<float>(row) }, 0.0f, true, false);
					}
				}
			}

			const float aft = -half * 0.76f;

			for (int level = 0; level < 5; ++level)
			{
				const float y = deck - 1.0f + 2.9f * static_cast<float>(level);
				const float w = 7.0f - 0.5f * static_cast<float>(level);
				const float d = level == 4 ? beam + 0.8f : 8.6f - 0.5f * static_cast<float>(level);
				props.Box({ aft, y + 1.45f, middle }, { w, 1.45f, d }, glm::mat3(1.0f), White);
				props.Box({ aft, y + 2.94f, middle }, { w + 0.6f, 0.07f, d + 0.6f }, glm::mat3(1.0f), Rust);
				Rail(props, { aft - w - 0.5f, y + 3.0f, middle + d + 0.5f }, { aft + w + 0.5f, y + 3.0f, middle + d + 0.5f }, 1.0f, 2.2f, White);

				for (int k = 0; k < 6; ++k)
				{
					const float x = aft - w + 1.1f + (2.0f * w - 2.2f) * static_cast<float>(k) / 5.0f;
					const bool lit = g.Pick(5) < 3;
					(lit ? g.Flat("Glows:ship") : props).Box({ x, y + 1.7f, middle + d + 0.02f }, { level == 4 ? 0.62f : 0.38f, 0.42f, 0.03f }, glm::mat3(1.0f), lit ? static_cast<int>(GlowWindow) : static_cast<int>(Glass));
				}
			}

			FlatMesh funnel;
			funnel.Lathe({ { 2.1f, 0.0f }, { 1.9f, 6.2f }, { 2.0f, 6.3f }, { 2.0f, 6.8f }, { 1.7f, 6.8f }, { 1.6f, 4.0f } }, 28, Orange, { aft - 9.5f, deck + 5.0f, middle });
			funnel.SmoothNormals(35.0f);
			props.Append(funnel);
			props.Box({ aft - 9.5f, deck + 2.0f, middle }, { 3.0f, 3.0f, 4.0f }, glm::mat3(1.0f), White);
			g.Fumes.push_back({ Fume::Smoke, { aft - 9.5f, deck + 12.0f, middle }, { 0.2f, 1, 0 }, 2.2f });
			Truss(props, { aft, deck + 13.4f, middle }, { aft, deck + 22.0f, middle }, 0.4f, 1.2f, 0.05f, White, { 1, 0, 0 });
			g.Flat("Glows:ship").Cylinder({ aft, deck + 22.3f, middle }, { 0, 1, 0 }, 0.16f, 0.2f, 12, GlowRed, GlowRed, true);

			// The anchor in its hawse, chain down to the water.
			const float ax = half * 0.8f;
			const float az = middle + depth(ax, 0.75f) + 0.25f;
			Chain(props, { ax, deck * 0.62f, az + 0.1f }, deck * 0.62f + 2.6f, 0.62f, RustDark);
			props.Box({ ax, deck * 0.68f, az }, { 0.9f, 0.9f, 0.18f }, glm::mat3(1.0f), RustDark);

			// Her name, and the screen hung over the side.
			g.Material("ShipName",
				[](const std::string& name)
				{
					Picture letters(2048, 256, glm::vec3(0.78f, 0.77f, 0.72f), 0.0f);
					letters.Text("MV STUBBORN MARIE", { 1024, 128 }, 170, 1960, Type::Stencil, { 0.8f, 0.79f, 0.74f });
					letters.Each(
						[](int x, int y, glm::vec3& c, float& a)
						{
							const float worn = Fbm(static_cast<float>(x) * 0.03f, static_cast<float>(y) * 0.02f, 4, 9u);
							a *= 1.0f - glm::smoothstep(0.52f, 0.62f, worn);
							c *= 0.8f + 0.3f * worn;
						});
					const TextureImage image = letters.ToImage();
					MaterialSpec spec;
					spec.Name = name;
					spec.Color = &image;
					spec.Masked = true;
					spec.Cutoff = 0.5f;
					spec.Roughness = 0.6f;
					return Engine::Procedural::PrepareMaterial(spec);
				});
			g.NoShadow.push_back("ShipName");
			Panel(g.Uv("ShipName"), { half * 0.5f, deck - 1.7f, side + 0.06f }, { 1, 0, 0 }, up, 7.6f, 0.95f);
		}

		// A ship-to-shore crane: four legs astride the end of the pier, a boom out over the water.
		void Gantry(Ground& g, const glm::vec3& at, float out)
		{
			FlatMesh& props = g.Flat(at.x < 0.0f ? "Props:craneleft" : "Props:craneright");
			const int color = at.x < 0.0f ? Red : Blue;
			constexpr float Wide = 7.5f;
			constexpr float Deep = 9.0f;
			constexpr float High = 30.0f;

			for (const float x : { -Wide, Wide })
			{
				for (const float z : { -Deep, Deep })
				{
					const glm::vec3 foot = at + glm::vec3(x, 1.6f, z);
					props.Box((foot + at + glm::vec3(x, High, z * 0.86f)) * 0.5f, { 0.62f, 0.5f * glm::length(glm::vec3(0, High - 1.6f, z * 0.14f)), 0.62f }, glm::mat3(glm::vec3(1, 0, 0), glm::normalize(glm::vec3(0, High - 1.6f, -z * 0.14f)), glm::normalize(glm::vec3(0, z * 0.14f, High - 1.6f))), color);
					// Bogies.
					props.Box(at + glm::vec3(x, 1.15f, z), { 0.5f, 0.5f, 1.9f }, glm::mat3(1.0f), SteelDark);

					for (int w = 0; w < 4; ++w)
					{
						props.Cylinder(at + glm::vec3(x, 0.42f, z - 1.35f + 0.9f * static_cast<float>(w)), { 1, 0, 0 }, 0.4f, 0.22f, 18, Steel, SteelDark, true);
					}
				}

				Bar(props, at + glm::vec3(x, 11.0f, -Deep), at + glm::vec3(x, 11.0f, Deep), 0.55f, color);
				Bar(props, at + glm::vec3(x, 11.4f, -Deep), at + glm::vec3(x, High - 1.0f, Deep * 0.86f), 0.28f, color);
				Bar(props, at + glm::vec3(x, High, -Deep), at + glm::vec3(x, High, Deep), 0.6f, color);
			}

			for (const float z : { -Deep * 0.86f, Deep * 0.86f })
			{
				Bar(props, at + glm::vec3(-Wide, High, z), at + glm::vec3(Wide, High, z), 0.6f, color);
				Bar(props, at + glm::vec3(-Wide, High - 9.0f, z), at + glm::vec3(Wide, High - 9.0f, z), 0.4f, color);
			}

			// The boom: along z, over the ship and the sea behind her.
			for (const float x : { -2.2f, 2.2f })
			{
				Truss(props, at + glm::vec3(x, High + 1.8f, Deep + 6.0f), at + glm::vec3(x, High + 1.8f, -out), 0.85f, 3.0f, 0.13f, color);
				Bar(props, at + glm::vec3(x, High + 2.4f, 0), at + glm::vec3(x * 0.5f, High + 14.0f, -2.0f), 0.3f, color);
				Tube(props, at + glm::vec3(x * 0.5f, High + 14.0f, -2.0f), at + glm::vec3(x, High + 2.6f, -out * 0.55f), 0.09f, 8, Steel);
				Tube(props, at + glm::vec3(x * 0.5f, High + 14.0f, -2.0f), at + glm::vec3(x, High + 2.6f, -out * 0.95f), 0.09f, 8, Steel);
				Tube(props, at + glm::vec3(x * 0.5f, High + 14.0f, -2.0f), at + glm::vec3(x, High + 2.6f, Deep + 5.0f), 0.09f, 8, Steel);
			}

			Bar(props, at + glm::vec3(-1.1f, High + 14.0f, -2.0f), at + glm::vec3(1.1f, High + 14.0f, -2.0f), 0.3f, color);
			props.Box(at + glm::vec3(0, High + 4.4f, Deep + 1.0f), { 3.0f, 1.9f, 4.6f }, glm::mat3(1.0f), White);
			// The trolley, its cab, and a box on its way ashore.
			Mover load;
			load.Name = "Gantry load";
			load.Material = "Props";
			FlatMesh& m = load.Flat;
			m.Box({ 0, 0.4f, 0 }, { 2.6f, 0.4f, 2.0f }, glm::mat3(1.0f), SteelDark);
			m.Box({ 2.9f, -1.3f, 0.4f }, { 0.9f, 1.1f, 1.0f }, glm::mat3(1.0f), White);
			m.Box({ 2.9f, -1.6f, -0.05f }, { 0.75f, 0.7f, 0.62f }, glm::mat3(1.0f), Glass);

			for (const float x : { -1.4f, 1.4f })
			{
				for (const float z : { -0.9f, 0.9f })
				{
					Tube(m, { x, 0, z }, { x, -9.0f, z }, 0.025f, 5, SteelDark, false);
				}
			}

			m.Box({ 0, -9.15f, 0 }, { 3.0f, 0.18f, 1.2f }, glm::mat3(1.0f), Yellow);
			m.Append(Container(6.06f, at.x < 0.0f ? static_cast<int>(Teal) : static_cast<int>(Orange)), Place({ 0, -9.35f - BoxHigh, 0 }));
			const glm::vec3 track = at + glm::vec3(0, High + 0.1f, 0);
			const float phase = at.x < 0.0f ? 0.0f : 2.4f;
			load.Moves = { GroundMotion::Container, phase, out };
			load.Rest.At = track;
			g.Movers.push_back(std::move(load));
			Lamp work;
			work.Position = at + glm::vec3(0, High - 1.4f, 0);
			work.Direction = { 0, -1, 0 };
			work.Color = { 1.0f, 0.7f, 0.38f };
			work.Intensity = 1500.0f;
			work.Range = 40.0f;
			work.Cone = 0.75f;
			work.NightOnly = true;
			g.Lamps.push_back(work);
			g.Flat("Glows:cranes").Box(at + glm::vec3(0, High - 1.0f, 0), { 0.9f, 0.12f, 0.4f }, glm::mat3(1.0f), GlowSodium);
			Bar(props, at + glm::vec3(-Wide, High - 0.7f, 0), at + glm::vec3(Wide, High - 0.7f, 0), 0.2f, color);
			g.Flat("Glows:cranes").Cylinder(at + glm::vec3(0, High + 14.6f, -2.0f), { 0, 1, 0 }, 0.18f, 0.22f, 12, GlowRed, GlowRed, true);
		}

		void LampPost(Ground& g, const glm::vec3& foot, float yaw)
		{
			FlatMesh& props = g.Flat("Props:posts");
			const glm::vec3 arm = Yaw(yaw) * glm::vec3(0, 0, 1.5f);
			Tube(props, foot, foot + glm::vec3(0, 7.6f, 0), 0.075f, 12, Steel);
			Tube(props, foot + glm::vec3(0, 7.55f, 0), foot + glm::vec3(0, 7.9f, 0) + arm, 0.045f, 8, Steel);
			props.Box(foot + glm::vec3(0, 7.88f, 0) + arm, { 0.16f, 0.07f, 0.34f }, Yaw(yaw), SteelDark);
			g.Flat("Glows:posts").Box(foot + glm::vec3(0, 7.79f, 0) + arm, { 0.12f, 0.025f, 0.28f }, Yaw(yaw), GlowSodium);
			Lamp lamp;
			lamp.Position = foot + glm::vec3(0, 7.6f, 0) + arm;
			lamp.Direction = glm::normalize(glm::vec3(0, -1, 0) + arm * 0.12f);
			lamp.Color = { 1.0f, 0.58f, 0.24f };
			lamp.Intensity = 170.0f;
			lamp.Range = 17.0f;
			lamp.Cone = 1.05f;
			lamp.NightOnly = true;
			g.Lamps.push_back(lamp);
		}

	} // namespace

	void BuildDocks(Ground& g)
	{
		const float hl = g.P.HalfLength;
		const float hw = g.P.HalfWidth;

		for (std::size_t k = 0; k < BoxColors.size(); ++k)
		{
			g.Shared["BoxS" + std::to_string(k)].Flat = Container(6.06f, BoxColors[k]);
			g.Shared["BoxL" + std::to_string(k)].Flat = Container(12.19f, BoxColors[k]);
		}

		g.Material("Quay",
			[](const std::string& name)
			{
				Picture quay(1024, 1024, glm::vec3(0.4f));
				quay.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 1024.0f;
						const float v = static_cast<float>(y) / 1024.0f;
						const float large = TileFbm(u, v, 3, 5, 3u);
						const float fine = TileFbm(u, v, 40, 3, 4u);
						c = glm::mix(glm::vec3(0.31f, 0.325f, 0.33f), glm::vec3(0.45f, 0.45f, 0.43f), large) * (0.84f + 0.3f * fine);
						const float joint = std::min(std::abs(glm::fract(u * 2.0f + 0.5f) - 0.5f), std::abs(glm::fract(v * 2.0f + 0.5f) - 0.5f)) * 512.0f;
						c *= 1.0f - 0.7f * (1.0f - glm::smoothstep(1.5f, 3.5f, joint));
						c = glm::mix(c, glm::vec3(0.36f, 0.22f, 0.13f), 0.5f * glm::smoothstep(0.62f, 0.78f, TileFbm(u, v, 7, 4, 9u)));
						c *= 1.0f - 0.16f * glm::smoothstep(0.56f, 0.7f, TileFbm(u, v, 5, 4, 10u));
					});
				return FromPicture(name, quay.ToImage(), 1.1f, 0.72f, 0.5f);
			});
		g.Material("Planks", [](const std::string& name) { return FromPicture(name, Engine::Procedural::MakePlankTexture({ 0.55f, 0.52f, 0.47f }, 15u), 1.4f, 0.85f, 0.2f); });
		g.Material("Sea",
			[](const std::string& name)
			{
				MaterialSpec spec;
				spec.Name = name;
				spec.Tint = { 0.012f, 0.035f, 0.045f };
				spec.Roughness = 0.12f;
				spec.Water = true;
				spec.NormalScale = 0.55f;
				spec.Flow = 0.5f;
				return Engine::Procedural::PrepareMaterial(spec);
			});
		g.NoShadow.push_back("Sea");
		g.Snowy.insert(g.Snowy.end(), { "Quay", "Planks" });
		AddFacades(g, { 0.42f, 0.4f, 0.38f }, 0.4f, 2.0f);

		const float far = -(hw + FarClear);
		const float wide = hl + 6.0f;
		// Ground rows, then two storeys of containers.
		Steps(g, "Planks:rows", { -wide, 0, far }, { wide, 0, far }, { 0, 1 }, 3, 0.85f, 0.3f, 1.7f, 0.92f);
		const float stack = far - 2.55f - 0.1f;
		BoxTerrace(g, { -wide, 0, stack }, { wide, 0, stack }, { 0, 1 }, 2);
		const float quay = stack - 2.0f * 2.54f - 3.2f; // Its edge.
		const float end = hl + EndClear;

		for (const float side : { -1.0f, 1.0f })
		{
			const glm::vec3 a(side * end, 0, side < 0.0f ? hw - 1.0f : -hw - 1.5f);
			const glm::vec3 b(side * end, 0, side < 0.0f ? -hw - 1.5f : hw - 1.0f);
			Steps(g, "Planks:ends", a, b, { -side, 0 }, 3, 0.85f, 0.3f, 1.7f, 0.9f);
			BoxTerrace(g, a + glm::vec3(side * 2.65f, 0, 0), b + glm::vec3(side * 2.65f, 0, 0), { -side, 0 }, 1);
		}

		NearTerrace(g, "Planks", 3.6f, hl + 6.0f, 7, 1.7f, 0.8f);

		// The slab, its edge beams, fenders, bollards; the harbour round it.
		const float x1 = hl + 52.0f;
		const float z1 = hw + 72.0f;
		constexpr float Water = -2.7f;
		Surround(g, "Quay", -x1, x1, quay, z1, 8.0f);
		UvMesh& walls = g.Uv("Quay:walls");
		Sheet(walls, { 0, -2.5f, quay }, { -1, 0, 0 }, { 0, -1, 0 }, x1, 2.5f, 8.0f);
		Sheet(walls, { 0, -2.5f, z1 }, { 1, 0, 0 }, { 0, -1, 0 }, x1, 2.5f, 8.0f);
		Sheet(walls, { x1, -2.5f, (quay + z1) * 0.5f }, { 0, 0, -1 }, { 0, -1, 0 }, (z1 - quay) * 0.5f, 2.5f, 8.0f);
		Sheet(walls, { -x1, -2.5f, (quay + z1) * 0.5f }, { 0, 0, 1 }, { 0, -1, 0 }, (z1 - quay) * 0.5f, 2.5f, 8.0f);
		FlatMesh& edge = g.Flat("Props:edge");

		for (float x = -x1 + 3.0f; x < x1; x += 7.0f)
		{
			// Tyres hung as fenders, bollards over them.
			edge.Cylinder({ x, -1.1f, quay - 0.22f }, { 0, 0, 1 }, 0.62f, 0.2f, 22, Rubber, Black, true);
			FlatMesh bollard;
			bollard.Lathe({ { 0.0f, 0.0f }, { 0.34f, 0.0f }, { 0.32f, 0.06f }, { 0.2f, 0.12f }, { 0.18f, 0.4f }, { 0.3f, 0.5f }, { 0.3f, 0.58f }, { 0.2f, 0.66f }, { 0.0f, 0.68f } }, 18, SteelDark, { x + 2.5f, 0.0f, quay + 0.8f });
			bollard.SmoothNormals(40.0f);
			edge.Append(bollard);
		}

		edge.Box({ 0, 0.09f, quay + 0.2f }, { x1, 0.09f, 0.2f }, glm::mat3(1.0f), Yellow);

		UvMesh& sea = g.Uv("Sea");
		constexpr float Reach = 900.0f;
		constexpr int Tiles = 12;

		for (int i = 0; i < Tiles; ++i)
		{
			for (int k = 0; k < Tiles; ++k)
			{
				const auto at = [](int n) { return -Reach + 2.0f * Reach * static_cast<float>(n) / Tiles; };
				sea.Quad({ at(i), Water, at(k + 1) }, { at(i + 1), Water, at(k + 1) }, { at(i + 1), Water, at(k) }, { at(i), Water, at(k) }, glm::vec2(at(i), at(k + 1)) / 12.0f, glm::vec2(at(i + 1), at(k + 1)) / 12.0f,
					glm::vec2(at(i + 1), at(k)) / 12.0f, glm::vec2(at(i), at(k)) / 12.0f);
			}
		}

		// The freighter and her screen.
		const float shipSide = quay - 2.0f;
		const float shipHalf = std::max(hl * 1.35f + 26.0f, 58.0f);
		constexpr float Deck = 21.5f;
		Freighter(g, shipSide, shipHalf, Deck);
		const float screenHalf = std::clamp(hl * 0.55f, 9.5f, 13.4f);
		ScreenSpot screen;
		screen.Centre = { 0.0f, 8.2f + screenHalf * 9.0f / 16.0f, shipSide + 0.75f };
		screen.HalfWidth = screenHalf;
		screen.HalfHeight = screenHalf * 9.0f / 16.0f;
		screen.View = 1;
		g.Screens.push_back(screen);
		FlatMesh& rig = g.Flat("Props:screen");
		const glm::vec3 c = screen.Centre;
		const float w = screen.HalfWidth;
		const float h = screen.HalfHeight;
		rig.Box(c - glm::vec3(0, 0, 0.32f), { w + 0.25f, h + 0.25f, 0.26f }, glm::mat3(1.0f), Black);

		for (const float s : { -1.0f, 1.0f })
		{
			rig.Box(c + glm::vec3(s * (w + 0.17f), 0, 0.0f), { 0.13f, h + 0.3f, 0.12f }, glm::mat3(1.0f), SteelDark);
			rig.Box(c + glm::vec3(0, s * (h + 0.17f), 0.0f), { w + 0.3f, 0.13f, 0.12f }, glm::mat3(1.0f), SteelDark);
		}

		for (const float s : { -0.8f, -0.27f, 0.27f, 0.8f })
		{
			Tube(rig, c + glm::vec3(s * w, h, -0.1f), { s * w, Deck + 0.1f, shipSide - 0.1f }, 0.05f, 8, Steel);
			Lamp glow;
			glow.Position = c + glm::vec3(s * w, -h * 0.5f, 2.4f);
			glow.Color = { 0.62f, 0.8f, 1.0f };
			glow.Intensity = 150.0f;
			glow.Range = 24.0f;
			glow.Screen = true;
			g.Lamps.push_back(glow);
		}

		Gantry(g, { -hl - 26.0f, 0, quay + 11.0f }, 46.0f);
		Gantry(g, { hl + 26.0f, 0, quay + 11.0f }, 46.0f);

		// The hull is a cliff in the dark without these on the quay under it.
		for (float x = -hl - 14.0f; x <= hl + 14.1f; x += 14.0f)
		{
			Lamp wash;
			wash.Position = { x, 11.0f, -hw - 20.0f };
			wash.Direction = glm::normalize(glm::vec3(0.0f, 0.35f, -1.0f));
			wash.Color = { 0.62f, 0.8f, 0.86f };
			wash.Intensity = 210.0f;
			wash.Range = 34.0f;
			wash.Cone = 1.2f;
			wash.NightOnly = true;
			g.Lamps.push_back(wash);
		}

		// Flood masts, sodium lamps, more boxes.
		for (const Flood& flood : StadiumFloods(g.Stadium, g.P))
		{
			const glm::vec3 ahead = glm::normalize(flood.Target - flood.Position);
			const glm::vec3 foot(flood.Position.x - ahead.x * 1.2f, 0.0f, flood.Position.z - ahead.z * 1.2f);
			FlatMesh& props = g.Flat("Props:posts");
			Tube(props, foot, { foot.x, flood.Position.y + 1.2f, foot.z }, 0.26f, 18, Steel);
			props.Box(foot + glm::vec3(0, 0.35f, 0), { 0.9f, 0.35f, 0.9f }, glm::mat3(1.0f), Yellow);
			FloodBank(props, g.Uv("Flood"), flood);
		}

		for (const float side : { -1.0f, 1.0f })
		{
			LampPost(g, { side * (hl + 14.5f), 0, -hw * 0.4f }, -side * 0.5f * Pi);
			LampPost(g, { side * (hl + 14.5f), 0, hw * 0.9f }, -side * 0.5f * Pi);
			LampPost(g, { side * hl * 0.5f, 0, hw + 28.5f }, Pi);

			for (int k = 0; k < 9; ++k)
			{
				const glm::vec3 at(side * (hl + 20.0f + 13.0f * static_cast<float>(k % 3)), 0, hw + 16.0f + 11.0f * static_cast<float>(k / 3));

				for (int y = 0; y < 1 + g.Pick(3); ++y)
				{
					PlaceBox(g, at + glm::vec3(g.Random(-0.1f, 0.1f), BoxHigh * static_cast<float>(y), 0), g.Random(-0.02f, 0.02f), true, k < 3);
				}
			}
		}

		// Across the water: another quay, warehouses, other cranes, their lights.
		for (int k = 0; k < 44; ++k)
		{
			const float t = (static_cast<float>(k) + 0.5f) / 44.0f * 2.0f * Pi;
			g.Flat("Props:shore").Box({ std::cos(t) * 330.0f, Water + (k % 2 ? 0.6f : 0.9f), std::sin(t) * 330.0f }, { 30.0f, 2.6f, 58.0f }, Yaw(-t + 0.5f * Pi), k % 2 ? ConcreteDark : Concrete);
		}

		for (int k = 0; k < 34; ++k)
		{
			const float t = (static_cast<float>(k) + 0.5f) / 34.0f * 2.0f * Pi;
			const float r = 300.0f + 40.0f * Hash(k, 3, 8u);
			const glm::vec3 foot(std::cos(t) * r, Water, std::sin(t) * r);
			Tower(g, "Facade:shore", foot, { g.Random(14.0f, 26.0f), g.Random(10.0f, 16.0f) }, g.Random(10.0f, 70.0f), std::array{ 4, 1, 0, 6 }[static_cast<std::size_t>(g.Pick(4))], -t + 0.5f * Pi);

			if (k % 5 == 0)
			{
				FlatMesh& props = g.Flat("Props:shore");
				const glm::vec3 at(std::cos(t + 0.08f) * (r - 40.0f), Water, std::sin(t + 0.08f) * (r - 40.0f));

				for (const glm::vec3& leg : { glm::vec3(-8, 0, -8), glm::vec3(8, 0, -8), glm::vec3(-8, 0, 8), glm::vec3(8, 0, 8) })
				{
					Bar(props, at + leg, at + leg + glm::vec3(0, 42.0f, 0), 0.9f, RustDark);
				}

				Bar(props, at + glm::vec3(-40, 43, 0), at + glm::vec3(26, 43, 0), 1.3f, RustDark);
				Bar(props, at + glm::vec3(0, 44, 0), at + glm::vec3(0, 60, 0), 0.8f, RustDark);
				g.Flat("Glows:shore").Box(at + glm::vec3(0, 60.8f, 0), { 0.7f, 0.7f, 0.7f }, glm::mat3(1.0f), GlowRed);
			}
		}

		g.NoShadow.push_back("Facade");

		for (int k = 0; k < 9; ++k)
		{
			const int level = k % 2;
			g.Flags.push_back({ g.Random(-wide, wide) * 0.93f, BoxHigh * static_cast<float>(level + 1) + 0.02f, stack - 2.54f * (static_cast<float>(level) + 0.5f) + 0.72f, 0.0f });
		}
	}

} // namespace SuperStrikers::Grounds
