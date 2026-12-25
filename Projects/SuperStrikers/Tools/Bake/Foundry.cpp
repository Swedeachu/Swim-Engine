#include "Tools/Bake/Kit.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>

// OLD NUMBER FIVE: a melting shop that never stopped. Runners of molten steel down both sides of
// the boards, a ladle pouring at one end, the furnace open at the other, the crowd on the galleries.
namespace SuperStrikers::Grounds
{

	namespace
	{

		constexpr float Roof = 26.0f;

		void AddMelt(Ground& g)
		{
			// Liquid steel: white-hot where it is open, a skin of slag cracking as it goes.
			g.Material("Molten",
				[](const std::string& name)
				{
					constexpr int S = 512;
					Picture crust(S, S, glm::vec3(0.05f));
					Picture glow(S, S, glm::vec3(0.0f));

					for (int y = 0; y < S; ++y)
					{
						for (int x = 0; x < S; ++x)
						{
							const float u = static_cast<float>(x) / S;
							const float v = static_cast<float>(y) / S;
							const float warpX = u + 0.05f * (TileFbm(u, v, 4, 3, 3u) - 0.5f);
							const float warpY = v + 0.05f * (TileFbm(u, v, 4, 3, 4u) - 0.5f);
							const float skin = TileFbm(warpX, warpY, 5, 5, 5u);
							const float crack = 1.0f - glm::smoothstep(0.0f, 0.05f, std::abs(TileFbm(warpX, warpY, 7, 4, 6u) - 0.5f));
							const float heat = glm::clamp(1.25f - 1.5f * glm::smoothstep(0.42f, 0.66f, skin) + 0.65f * crack, 0.05f, 1.0f);
							const glm::vec3 color = glm::mix(glm::mix(glm::vec3(0.28f, 0.03f, 0.01f), glm::vec3(1.0f, 0.36f, 0.06f), glm::smoothstep(0.05f, 0.5f, heat)), glm::vec3(1.0f, 0.86f, 0.5f), glm::smoothstep(0.55f, 1.0f, heat));
							glow.Blend(x, y, color * (0.25f + 0.75f * heat), 1.0f);
							crust.Blend(x, y, glm::vec3(0.09f, 0.075f, 0.07f), 1.0f);
						}
					}

					const TextureImage dark = crust.ToImage();
					const TextureImage hot = glow.ToImage();
					MaterialSpec spec;
					spec.Name = name;
					spec.Color = &dark;
					spec.Emissive = &hot;
					spec.EmissiveFactor = glm::vec3(13.0f, 9.5f, 7.5f);
					spec.Roughness = 0.5f;
					return Engine::Procedural::PrepareMaterial(spec);
				});
			g.NoShadow.push_back("Molten");
		}

		// A runner of firebrick along x, the steel in it moving.
		void Runner(Ground& g, float z, float x0, float x1, float half, float speed)
		{
			UvMesh& brick = g.Uv("Firebrick:runners");
			constexpr float High = 0.42f;
			constexpr float Lip = 0.22f;
			const float middle = (x0 + x1) * 0.5f;
			const float length = (x1 - x0) * 0.5f;

			for (const float side : { -1.0f, 1.0f })
			{
				const float at = z + side * (half + Lip);
				brick.Box({ middle, High * 0.5f, at }, { length, High * 0.5f, Lip }, glm::mat3(1.0f), 1.6f);
			}

			brick.Box({ x0 - Lip, High * 0.5f, z }, { Lip, High * 0.5f, half + 2.0f * Lip }, glm::mat3(1.0f), 1.6f);
			brick.Box({ x1 + Lip, High * 0.5f, z }, { Lip, High * 0.5f, half + 2.0f * Lip }, glm::mat3(1.0f), 1.6f);
			// One repeat longer than the runner, sliding under its end blocks.
			constexpr float Tile = 3.2f;
			Mover steel;
			steel.Name = "Molten steel";
			steel.Material = "Molten";
			steel.Shadows = false;
			const int pieces = static_cast<int>(std::ceil((x1 - x0) / Tile));
			const float start = x0;

			for (int k = 0; k < pieces; ++k)
			{
				const float a = start + Tile * static_cast<float>(k);
				const float b = std::min(a + Tile, x1);
				steel.Uv.Quad({ a - middle, 0.0f, half }, { b - middle, 0.0f, half }, { b - middle, 0.0f, -half }, { a - middle, 0.0f, -half }, { 0, 2.0f * half / Tile }, { (b - a) / Tile, 2.0f * half / Tile }, { (b - a) / Tile, 0 }, { 0, 0 });
			}

			steel.Moves = { GroundMotion::MoltenSteel, 0.0f, length, speed };
			steel.Rest.At = { middle, 0.27f, z };
			g.Movers.push_back(std::move(steel));

			for (float x = x0 + 2.0f; x < x1; x += 5.5f)
			{
				Lamp heat;
				heat.Position = { x, 1.0f, z };
				heat.Color = { 1.0f, 0.38f, 0.09f };
				heat.Intensity = 62.0f;
				heat.Range = 9.5f;
				heat.Flicker = 0.12f;
				g.Lamps.push_back(heat);
			}

			for (float x = x0 + 4.0f; x < x1; x += 9.0f)
			{
				g.Fumes.push_back({ Fume::Embers, { x, 0.5f, z }, { 0, 1, 0 }, 0.9f });
			}
		}

		// A gallery of steel plate on columns, people along it.
		void Gallery(Ground& g, const glm::vec3& a, const glm::vec3& b, const glm::vec2& facing, float y, int rows, bool columns)
		{
			const glm::vec3 front(facing.x, 0, facing.y);
			const glm::vec3 along = glm::normalize(b - a);
			const float length = glm::length(b - a);
			const float yaw = std::atan2(-along.z, along.x);
			constexpr float Depth = 0.86f;
			const float deep = Depth * static_cast<float>(rows) + 0.3f;
			FlatMesh& props = g.Flat("Props:gallery" + std::to_string(static_cast<int>(facing.x)));
			UvMesh& plate = g.Uv("Plate:gallery");
			const glm::vec3 middle = a + along * (length * 0.5f) - front * (deep * 0.5f);

			if (y > 0.5f)
			{
				plate.Box(middle + glm::vec3(0, y - 0.04f, 0), { length * 0.5f, 0.04f, deep * 0.5f }, Yaw(yaw), 2.0f);
				const glm::vec3 lip = a + glm::vec3(0, y - 0.24f, 0);
				Beam(props, lip, lip + along * length, 0.18f, 0.36f, g.Pick(2) ? Yellow : RustDark);
			}

			for (int r = 0; r < rows; ++r)
			{
				const float lift = 0.34f * static_cast<float>(r);

				if (r > 0)
				{
					plate.Box(a + along * (length * 0.5f) - front * (Depth * (static_cast<float>(r) + 0.5f) + 0.2f) + glm::vec3(0, y + lift * 0.5f, 0), { length * 0.5f - 0.05f, lift * 0.5f, Depth * 0.5f }, Yaw(yaw), 2.0f);
				}

				const glm::vec3 feet = a - front * (Depth * (static_cast<float>(r) + 0.45f) + 0.2f) + glm::vec3(0, y + lift, 0);
				g.Row(feet + along * 0.4f, feet + along * (length - 0.4f), facing, 0.88f);
			}

			Rail(props, a + glm::vec3(0, y, 0) - front * 0.06f, b + glm::vec3(0, y, 0) - front * 0.06f, 1.0f, 2.0f, Yellow);

			if (columns)
			{
				const int bays = std::max(static_cast<int>(length / 7.0f), 1);

				for (int k = 0; k <= bays; ++k)
				{
					const glm::vec3 at = a + along * (0.3f + (length - 0.6f) * static_cast<float>(k) / static_cast<float>(bays)) - front * (deep - 0.3f);
					Beam(props, at, at + glm::vec3(0, y - 0.1f, 0), 0.24f, 0.26f, RustDark, along);
					const glm::vec3 lip = at + front * (deep - 0.5f);
					Bar(props, at + glm::vec3(0, y - 1.8f, 0), lip + glm::vec3(0, y - 0.3f, 0), 0.07f, RustDark);
				}
			}
		}

		// The ladle: a bucket the size of a house on its yoke, tipped, and what runs out of it.
		void Ladle(Ground& g, const glm::vec3& at, float side)
		{
			const glm::vec3 pivot = at + glm::vec3(0, 8.6f, 0);
			Mover ladle;
			ladle.Name = "Ladle";
			ladle.Material = "Props";
			FlatMesh& m = ladle.Flat;
			m.Lathe({ { 0.0f, -2.5f }, { 1.45f, -2.5f }, { 1.6f, -2.35f }, { 1.95f, 1.7f }, { 2.1f, 1.72f }, { 2.1f, 2.0f }, { 1.72f, 2.0f }, { 1.62f, 1.2f }, { 1.45f, -1.8f }, { 0.0f, -1.8f } }, 36, RustDark);

			for (const float y : { -1.2f, 0.4f })
			{
				m.Cylinder({ 0, y, 0 }, { 0, 1, 0 }, 1.93f + 0.05f * y, 0.14f, 36, SteelDark, SteelDark, true);
			}

			m.SmoothNormals(35.0f);

			for (const float z : { -1.0f, 1.0f })
			{
				m.Cylinder({ 0, 0.3f, z * 2.25f }, { 0, 0, 1 }, 0.3f, 0.34f, 20, Steel, SteelBright, true);
			}

			// The spout, towards the mould.
			m.Box({ side * 2.15f, 1.72f, 0 }, { 0.42f, 0.16f, 0.4f }, glm::mat3(1.0f), RustDark);
			ladle.Moves.Motion = GroundMotion::Ladle;
			ladle.Rest = { pivot, glm::angleAxis(-side * 0.62f, glm::vec3(0, 0, 1)) };
			g.Movers.push_back(std::move(ladle));
			Mover melt;
			melt.Name = "Ladle melt";
			melt.Material = "Molten";
			melt.Shadows = false;

			for (int k = 0; k < 24; ++k)
			{
				const auto rim = [](int i)
				{
					const float a = static_cast<float>(i) / 24.0f * 2.0f * Pi;
					return glm::vec3(std::cos(a) * 1.6f, 0, std::sin(a) * 1.6f);
				};
				const glm::vec3 up(0, 1, 0);
				melt.Uv.Tri({ { 0, 0, 0 }, up, glm::vec2(0.5f) }, { rim(k + 1), up, glm::vec2(0.5f) + glm::vec2(rim(k + 1).x, rim(k + 1).z) * 0.3f }, { rim(k), up, glm::vec2(0.5f) + glm::vec2(rim(k).x, rim(k).z) * 0.3f });
			}

			melt.Moves.Motion = GroundMotion::Melt;
			melt.Rest.At = pivot + glm::vec3(0, 0.7f, 0);
			g.Movers.push_back(std::move(melt));

			// The yoke and its cables up to the travelling crane.
			FlatMesh& props = g.Flat("Props:crane");
			Bar(props, pivot + glm::vec3(0, 4.6f, -2.5f), pivot + glm::vec3(0, 4.6f, 2.5f), 0.36f, Yellow);

			for (const float z : { -2.5f, 2.5f })
			{
				props.Box(pivot + glm::vec3(0, 2.4f, z), { 0.22f, 2.3f, 0.12f }, glm::mat3(1.0f), SteelDark);

				for (const float x : { -0.25f, 0.25f })
				{
					Tube(props, pivot + glm::vec3(x, 4.8f, z * 0.7f), { pivot.x + x, Roof - 3.6f, pivot.z + z * 0.7f }, 0.04f, 6, SteelDark, false);
				}
			}

			// The stream: thick at the lip, thinning as it falls.
			const glm::vec3 lip = pivot + glm::vec3(side * 0.95f, 2.75f, 0) + glm::vec3(side * 1.05f, -1.45f, 0);
			const float mould = 1.7f;
			UvMesh stream;
			constexpr int Drop = 14;
			constexpr int Round = 12;
			const auto point = [&](int i, int k)
			{
				const float t = static_cast<float>(i) / Drop;
				const float a = static_cast<float>(k) / Round * 2.0f * Pi;
				const float r = glm::mix(0.24f, 0.1f, std::sqrt(t));
				const glm::vec3 centre(lip.x + side * 0.9f * std::sqrt(t), glm::mix(lip.y, mould, t), lip.z);
				return UvMesh::Vertex{ centre + glm::vec3(std::cos(a) * r, 0, std::sin(a) * r), { std::cos(a), 0, std::sin(a) }, { static_cast<float>(k) / Round * 0.5f, t * 1.6f } };
			};

			for (int i = 0; i < Drop; ++i)
			{
				for (int k = 0; k < Round; ++k)
				{
					stream.QuadSmooth(point(i, k), point(i, k + 1), point(i + 1, k + 1), point(i + 1, k));
				}
			}

			g.Uv("Molten:stream").Append(stream);
			// The mould it fills.
			const glm::vec3 foot(lip.x + side * 0.9f, 0, lip.z);
			FlatMesh box;
			box.Lathe({ { 1.9f, 0.0f }, { 1.9f, 1.9f }, { 1.5f, 1.9f }, { 1.45f, 1.4f } }, 32, SteelDark, foot);
			box.SmoothNormals(35.0f);
			props.Append(box);

			for (int k = 0; k < 24; ++k)
			{
				const float a = static_cast<float>(k) / 24.0f * 2.0f * Pi;
				const float b = static_cast<float>(k + 1) / 24.0f * 2.0f * Pi;
				const glm::vec3 up(0, 1, 0);
				const glm::vec3 c = foot + glm::vec3(0, mould, 0);
				g.Uv("Molten:stream").Tri({ c, up, glm::vec2(0.5f) }, { c + glm::vec3(std::cos(b), 0, std::sin(b)) * 1.5f, up, { 0.5f + 0.4f * std::cos(b), 0.5f + 0.4f * std::sin(b) } }, { c + glm::vec3(std::cos(a), 0, std::sin(a)) * 1.5f, up, { 0.5f + 0.4f * std::cos(a), 0.5f + 0.4f * std::sin(a) } });
			}

			g.Fumes.push_back({ Fume::Shower, foot + glm::vec3(0, mould + 0.1f, 0), { 0, 1, 0 }, 1.7f });
			g.Fumes.push_back({ Fume::Embers, foot + glm::vec3(0, mould + 1.0f, 0), { 0, 1, 0 }, 1.6f });
			g.Fumes.push_back({ Fume::Smoke, foot + glm::vec3(0, mould + 2.0f, 0), { 0, 1, 0 }, 1.7f });
			Lamp light;
			light.Position = foot + glm::vec3(-side * 1.0f, 4.2f, 0);
			light.Color = { 1.0f, 0.5f, 0.17f };
			light.Intensity = 1300.0f;
			light.Range = 34.0f;
			light.Flicker = 0.16f;
			light.Shadows = true;
			g.Lamps.push_back(light);
		}

		// The furnace: a wall of riveted plate and brick, its door open.
		void Furnace(Ground& g, const glm::vec3& at, float side)
		{
			FlatMesh& props = g.Flat("Props:furnace");
			UvMesh& brick = g.Uv("Firebrick:furnace");
			const glm::vec3 in(-side, 0, 0);
			const auto place = [&](float out, float y, float z) { return at + in * out + glm::vec3(0, y, z); };
			// Brick round a mouth 5 wide and 4 high.
			brick.Box(place(-1.5f, 5.5f, -5.25f), { 1.5f, 5.5f, 2.75f }, glm::mat3(1.0f), 2.0f);
			brick.Box(place(-1.5f, 5.5f, 5.25f), { 1.5f, 5.5f, 2.75f }, glm::mat3(1.0f), 2.0f);
			brick.Box(place(-1.5f, 8.5f, 0), { 1.5f, 2.5f, 2.5f }, glm::mat3(1.0f), 2.0f);
			brick.Box(place(-1.5f, 1.0f, 0), { 1.5f, 1.0f, 2.5f }, glm::mat3(1.0f), 2.0f);
			Panel(g.Uv("Molten:stream"), place(-1.6f, 4.0f, 0), glm::normalize(glm::cross(glm::vec3(0, 1, 0), in)), { 0, 1, 0 }, 2.5f, 2.0f, { 0, 0 }, { 1.4f, 1.1f });

			for (const float z : { -7.6f, -2.9f, 2.9f, 7.6f })
			{
				Beam(props, place(0.22f, 0, z), place(0.22f, 11.6f, z), 0.4f, 0.4f, RustDark, { 0, 0, 1 });

				for (float y = 0.6f; y < 11.4f; y += 0.7f)
				{
					for (const float d : { -0.13f, 0.13f })
					{
						props.Cylinder(place(0.44f, y, z + d), in, 0.045f, 0.02f, 8, Rust, Rust, true);
					}
				}
			}

			for (const float y : { 1.9f, 6.2f, 11.2f })
			{
				Beam(props, place(0.3f, y, -7.9f), place(0.3f, y, 7.9f), 0.4f, 0.5f, SteelDark);
			}

			// The door hauled up on chains; pipes over the top.
			props.Box(place(0.35f, 8.4f, 0), { 0.12f, 1.9f, 2.7f }, glm::mat3(1.0f), SteelDark);
			Chain(props, place(0.35f, Roof - 4.0f, -1.8f), Roof - 14.3f, 0.42f, Steel);
			Chain(props, place(0.35f, Roof - 4.0f, 1.8f), Roof - 14.3f, 0.42f, Steel);

			for (const float z : { -5.5f, 0.0f, 5.5f })
			{
				Tube(props, place(-1.8f, 11.0f, z), place(-1.8f, Roof - 0.5f, z), 0.75f, 24, z == 0.0f ? RustDark : Rust);
				props.Cylinder(place(-1.8f, 15.0f, z), { 0, 1, 0 }, 0.9f, 0.14f, 24, SteelDark, SteelDark, true);
			}

			Lamp light;
			light.Position = place(1.4f, 4.4f, 0);
			light.Color = { 1.0f, 0.42f, 0.12f };
			light.Intensity = 1100.0f;
			light.Range = 32.0f;
			light.Flicker = 0.22f;
			light.Shadows = true;
			g.Lamps.push_back(light);
			g.Fumes.push_back({ Fume::Shower, place(0.2f, 2.3f, 0), glm::normalize(in + glm::vec3(0, 0.7f, 0)), 1.1f });
			g.Fumes.push_back({ Fume::Smoke, place(0.4f, 6.4f, 0), glm::normalize(in * 0.3f + glm::vec3(0, 1, 0)), 1.6f });
		}

	} // namespace

	void BuildFoundry(Ground& g)
	{
		const float hl = g.P.HalfLength;
		const float hw = g.P.HalfWidth;
		AddMelt(g);
		g.Material("Firebrick",
			[](const std::string& name)
			{
				Picture brick(512, 512, glm::vec3(0.3f));
				brick.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float row = std::floor(static_cast<float>(y) / 32.0f);
						const float u = static_cast<float>(x) / 64.0f + (static_cast<int>(row) % 2 ? 0.5f : 0.0f);
						const int column = static_cast<int>(std::floor(u)) % 8;
						const float edge = std::min(std::min(glm::fract(u), 1.0f - glm::fract(u)) * 64.0f, std::min(glm::fract(static_cast<float>(y) / 32.0f), 1.0f - glm::fract(static_cast<float>(y) / 32.0f)) * 32.0f);
						const float tone = Hash(column, static_cast<int>(row), 3u);
						const float fine = TileFbm(static_cast<float>(x) / 512.0f, static_cast<float>(y) / 512.0f, 32, 3, 4u);
						c = glm::mix(glm::vec3(0.4f, 0.25f, 0.17f), glm::vec3(0.5f, 0.4f, 0.28f), tone) * (0.65f + 0.6f * fine);
						c = glm::mix(c, glm::vec3(0.1f, 0.085f, 0.08f), 0.75f * glm::smoothstep(0.42f, 0.7f, TileFbm(static_cast<float>(x) / 512.0f, static_cast<float>(y) / 512.0f, 4, 4, 5u)));
						c = glm::mix(glm::vec3(0.16f, 0.14f, 0.13f), c, glm::smoothstep(1.0f, 3.0f, edge));
					});
				return FromPicture(name, brick.ToImage(), 2.2f, 0.9f, 0.2f);
			});
		g.Material("Plate",
			[](const std::string& name)
			{
				// Tread plate: raised lozenges, worn bright.
				Picture plate(512, 512, glm::vec3(0.2f));
				plate.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 32.0f;
						const float v = static_cast<float>(y) / 32.0f;
						const bool odd = (static_cast<int>(u) + static_cast<int>(v)) % 2 != 0;
						const glm::vec2 q(glm::fract(u) - 0.5f, glm::fract(v) - 0.5f);
						const glm::vec2 turned = odd ? glm::vec2(q.x + q.y, q.x - q.y) : glm::vec2(q.x - q.y, q.x + q.y);
						const float stud = 1.0f - glm::smoothstep(0.75f, 1.0f, glm::length(turned / glm::vec2(0.52f, 0.13f)));
						const float large = TileFbm(static_cast<float>(x) / 512.0f, static_cast<float>(y) / 512.0f, 4, 4, 3u);
						c = glm::mix(glm::vec3(0.15f, 0.14f, 0.135f), glm::vec3(0.27f, 0.2f, 0.15f), large);
						c = glm::mix(c, glm::vec3(0.42f, 0.41f, 0.4f), 0.75f * stud);
					});
				return FromPicture(name, plate.ToImage(), 1.6f, 0.55f, 0.4f);
			});
		g.Material("Cinder",
			[](const std::string& name)
			{
				Picture floor(1024, 1024, glm::vec3(0.2f));
				floor.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 1024.0f;
						const float v = static_cast<float>(y) / 1024.0f;
						const float large = TileFbm(u, v, 5, 5, 3u);
						c = glm::mix(glm::vec3(0.12f, 0.11f, 0.105f), glm::vec3(0.27f, 0.245f, 0.225f), large) * (0.7f + 0.6f * TileFbm(u, v, 110, 2, 4u));
						c = glm::mix(c, glm::vec3(0.33f, 0.18f, 0.1f), 0.45f * glm::smoothstep(0.58f, 0.75f, TileFbm(u, v, 9, 4, 6u)));
					});
				return FromPicture(name, floor.ToImage(), 2.0f, 0.88f, 0.3f);
			});
		g.Material("Cladding",
			[](const std::string& name)
			{
				// Corrugated iron, sheet over sheet, holes of rust, a pane of daylight nowhere.
				Picture wall(1024, 1024, glm::vec3(0.2f));
				wall.Each(
					[](int x, int y, glm::vec3& c, float&)
					{
						const float u = static_cast<float>(x) / 1024.0f;
						const float v = static_cast<float>(y) / 1024.0f;
						const float wave = 0.5f + 0.5f * std::cos(u * 48.0f * 2.0f * Pi);
						const float rust = glm::smoothstep(0.4f, 0.66f, TileFbm(u, v * 0.5f, 6, 5, 3u) * 0.6f + TileFbm(u, v, 24, 3, 7u) * 0.4f);
						c = glm::mix(glm::vec3(0.21f, 0.23f, 0.24f), glm::vec3(0.33f, 0.18f, 0.1f), rust) * (0.45f + 0.65f * wave);
						const float lap = glm::fract(v * 3.0f);
						c *= 0.72f + 0.28f * glm::smoothstep(0.0f, 0.03f, lap);
						c *= 0.86f + 0.3f * (Hash(static_cast<int>(u * 8.0f), static_cast<int>(v * 3.0f), 9u) - 0.5f);
					});
				return FromPicture(name, wall.ToImage(), 2.6f, 0.7f, 0.3f);
			});

		const float far = -(hw + FarClear);
		const float wide = hl + 6.5f;
		const float end = hl + EndClear;
		const float x1 = hl + 25.0f;
		const float z0 = far - 11.0f;
		const float z1 = hw + 58.0f;
		Surround(g, "Cinder", -x1, x1, z0, z1, 6.0f);

		// Runners just behind the boards on both sides.
		Runner(g, -(g.Z() + 1.0f), -hl - 5.0f, hl + 5.0f, 0.62f, 0.42f);
		Runner(g, g.Z() + 1.0f, -hl - 5.0f, hl + 5.0f, 0.62f, -0.37f);

		// Galleries: the floor and two storeys over it, set back a step each.
		Gallery(g, { -wide, 0, far - 0.4f }, { wide, 0, far - 0.4f }, { 0, 1 }, 0.0f, 4, false);
		Gallery(g, { -wide, 0, far - 3.4f }, { wide, 0, far - 3.4f }, { 0, 1 }, 4.6f, 3, true);
		Gallery(g, { -wide, 0, far - 5.6f }, { wide, 0, far - 5.6f }, { 0, 1 }, 8.6f, 4, true);

		for (const float side : { -1.0f, 1.0f })
		{
			const glm::vec3 a(side * (end + 0.3f), 0, side < 0.0f ? hw - 1.0f : -hw - 1.0f);
			const glm::vec3 b(side * (end + 0.3f), 0, side < 0.0f ? -hw - 1.0f : hw - 1.0f);
			Gallery(g, a, b, { -side, 0 }, 0.0f, 4, false);
		}

		NearTerrace(g, "Plate", 4.4f, hl + 6.0f, 6, 2.0f, 0.8f);
		Ladle(g, { -hl - 16.8f, 0, -hw * 0.25f }, -1.0f);
		Furnace(g, { hl + 17.5f, 0, -hw * 0.2f }, 1.0f);

		// The hall: walls of cladding between columns, trusses, a slot of sky along the ridge.
		UvMesh& walls = g.Uv("Cladding:walls");
		constexpr float Tile = 6.0f;
		const auto wall = [&](const glm::vec3& centre, const glm::vec3& right, float half)
		{
			for (float s = -half; s < half - 0.01f; s += 12.0f)
			{
				const float w = std::min(12.0f, half - s) * 0.5f;
				Sheet(walls, centre + right * (s + w) + glm::vec3(0, Roof * 0.5f, 0), right, { 0, -1, 0 }, w, Roof * 0.5f, Tile);
			}
		};
		wall({ 0, 0, z0 }, { 1, 0, 0 }, x1);
		wall({ 0, 0, z1 }, { -1, 0, 0 }, x1);
		wall({ -x1, 0, (z0 + z1) * 0.5f }, { 0, 0, -1 }, (z1 - z0) * 0.5f);
		wall({ x1, 0, (z0 + z1) * 0.5f }, { 0, 0, 1 }, (z1 - z0) * 0.5f);
		// The roof, seen from under it: open over the middle of the pitch.
		UvMesh& roof = g.Uv("Cladding:roof");
		const float slot = 3.2f;
		const float slotX = hl + 10.0f;
		const auto ceiling = [&](float a, float b, float c, float d) { Sheet(roof, { (a + b) * 0.5f, Roof, (c + d) * 0.5f }, { 1, 0, 0 }, { 0, 0, -1 }, (b - a) * 0.5f, (d - c) * 0.5f, Tile); Sheet(roof, { (a + b) * 0.5f, Roof + 0.3f, (c + d) * 0.5f }, { 1, 0, 0 }, { 0, 0, 1 }, (b - a) * 0.5f, (d - c) * 0.5f, Tile); };
		ceiling(-x1, x1, z0, -slot);
		ceiling(-x1, x1, slot, z1);
		ceiling(-x1, -slotX, -slot, slot);
		ceiling(slotX, x1, -slot, slot);
		FlatMesh& frame = g.Flat("Props:hall");
		const int bays = std::max(static_cast<int>(std::round(2.0f * x1 / 11.0f)), 3);

		for (int k = 0; k <= bays; ++k)
		{
			const float x = -x1 + 0.5f + (2.0f * x1 - 1.0f) * static_cast<float>(k) / static_cast<float>(bays);
			Beam(frame, { x, 0, z0 + 0.4f }, { x, Roof - 1.6f, z0 + 0.4f }, 0.5f, 0.6f, RustDark, { 0, 0, 1 });
			Beam(frame, { x, 0, z1 - 0.4f }, { x, Roof - 1.6f, z1 - 0.4f }, 0.5f, 0.6f, RustDark, { 0, 0, 1 });
			Truss(frame, { x, Roof - 0.9f, z0 }, { x, Roof - 0.9f, z1 }, 0.62f, 3.4f, 0.075f, RustDark);
		}

		// The travelling crane's rails and bridge.
		for (const float z : { z0 + 1.4f, hw + 30.0f })
		{
			Beam(frame, { -x1, Roof - 3.4f, z }, { x1, Roof - 3.4f, z }, 0.5f, 0.9f, SteelDark);
		}

		for (const float dx : { -1.3f, 1.3f })
		{
			Beam(frame, { -hl - 16.8f + dx, Roof - 2.7f, z0 + 1.2f }, { -hl - 16.8f + dx, Roof - 2.7f, hw + 30.2f }, 0.5f, 1.1f, Yellow);
		}

		frame.Box({ -hl - 16.8f, Roof - 3.0f, -hw * 0.25f }, { 1.6f, 0.7f, 2.4f }, glm::mat3(1.0f), SteelDark);

		// Chains, hooks and pipes: the far wall is all of them.
		FlatMesh& chains = g.Flat("Props:chains");

		for (int k = 0; k < 16; ++k)
		{
			const float x = glm::mix(-hl - 7.0f, hl + 7.0f, (static_cast<float>(k) + g.Random(0.2f, 0.8f)) / 16.0f);
			const float z = far - 10.0f + g.Random(0.0f, 0.7f);
			const float length = g.Random(5.0f, 11.0f);
			Chain(chains, { x, Roof - 1.5f, z }, length, 0.34f, k % 3 ? Steel : RustDark);
			chains.Box({ x, Roof - 1.7f - length, z }, { 0.16f, 0.22f, 0.12f }, glm::mat3(1.0f), Yellow);
		}

		for (const float y : { 13.8f, 15.2f, 17.4f })
		{
			const float r = y > 16.0f ? 0.42f : 0.26f;
			Tube(chains, { -x1, y, z0 + 1.0f }, { x1, y, z0 + 1.0f }, r, 18, y > 16.0f ? Rust : SteelDark);

			for (float x = -x1 + 4.0f; x < x1; x += 7.0f)
			{
				chains.Cylinder({ x, y, z0 + 1.0f }, { 1, 0, 0 }, r + 0.09f, 0.08f, 18, SteelBright, Steel, true);
			}
		}

		// Lamps under tin shades along the galleries, lit day and night.
		for (float x = -hl; x <= hl + 0.1f; x += std::max(hl * 0.5f, 6.0f))
		{
			for (const auto& [y, z] : { std::pair{ 7.7f, far - 3.0f }, std::pair{ 12.6f, far - 5.4f } })
			{
				FlatMesh shade;
				shade.Lathe({ { 0.42f, -0.02f }, { 0.4f, 0.02f }, { 0.12f, 0.24f }, { 0.08f, 0.4f }, { 0.0f, 0.42f } }, 20, Green, { x, y, z });
				shade.SmoothNormals(40.0f);
				chains.Append(shade);
				Tube(chains, { x, y + 0.4f, z }, { x, y > 10.0f ? Roof - 1.5f : 8.4f, z - (y > 10.0f ? 0.0f : 2.8f) }, 0.015f, 5, Black, false);
				g.Flat("Glows:shades").Cylinder({ x, y + 0.02f, z }, { 0, 1, 0 }, 0.3f, 0.015f, 18, GlowWarm, GlowWarm);
				Lamp lamp;
				lamp.Position = { x, y - 0.15f, z };
				lamp.Direction = glm::normalize(glm::vec3(0, -1, -0.15f));
				lamp.Color = { 1.0f, 0.72f, 0.42f };
				lamp.Intensity = 75.0f;
				lamp.Range = 12.0f;
				lamp.Cone = 1.1f;
				g.Lamps.push_back(lamp);
			}
		}

		// Sparks off the roof now and then, and a grinder up on the top gallery.
		g.Fumes.push_back({ Fume::Sparks, { -hl * 0.45f, Roof - 2.0f, far - 6.0f }, { 0, -1, 0.1f }, 1.3f, glm::vec3(1.0f), 5.3f });
		g.Fumes.push_back({ Fume::Sparks, { hl * 0.6f, Roof - 2.0f, far - 7.0f }, { 0, -1, 0.1f }, 1.3f, glm::vec3(1.0f), 7.1f });
		g.Fumes.push_back({ Fume::Steam, { hl + 9.0f, 0.3f, far - 1.0f }, { 0, 1, 0 }, 1.0f });

		for (const Flood& flood : StadiumFloods(g.Stadium, g.P))
		{
			FloodBank(frame, g.Uv("Flood"), flood);
			Tube(frame, flood.Position + glm::vec3(0, 1.0f, 0), { flood.Position.x, Roof - 1.0f, flood.Position.z }, 0.07f, 8, SteelDark);
		}

		// The works' own screen, hung from the trusses over the far gallery.
		{
			ScreenSpot screen;
			screen.Centre = { 0, 17.0f, far - 8.6f };
			screen.HalfWidth = 4.8f;
			screen.HalfHeight = 2.7f;
			screen.View = 1;
			g.Screens.push_back(screen);
			frame.Box(screen.Centre - glm::vec3(0, 0, 0.3f), { 5.05f, 2.95f, 0.26f }, glm::mat3(1.0f), RustDark);

			for (const float s : { -1.0f, 1.0f })
			{
				frame.Box(screen.Centre + glm::vec3(s * 4.95f, 0, 0), { 0.14f, 3.0f, 0.12f }, glm::mat3(1.0f), Rust);
				frame.Box(screen.Centre + glm::vec3(0, s * 2.85f, 0), { 5.09f, 0.14f, 0.12f }, glm::mat3(1.0f), Rust);
				Chain(chains, { s * 3.8f, Roof - 1.5f, screen.Centre.z - 0.3f }, Roof - 1.5f - 19.9f, 0.3f, Steel);
			}

			Lamp glow;
			glow.Position = screen.Centre + glm::vec3(0, -0.5f, 1.2f);
			glow.Direction = glm::normalize(glm::vec3(0, -0.7f, 1.0f));
			glow.Color = { 0.6f, 0.78f, 1.0f };
			glow.Intensity = 90.0f;
			glow.Range = 22.0f;
			glow.Cone = 1.2f;
			glow.Screen = true;
			g.Lamps.push_back(glow);
		}

		// Ingots cooling behind the camera's side, still red.
		for (int k = 0; k < 12; ++k)
		{
			const glm::vec3 at((k % 2 ? 1.0f : -1.0f) * (hl + 9.0f + 3.0f * static_cast<float>(k % 3)), 0, hw + 14.0f + 5.0f * static_cast<float>(k / 2));
			const bool hot = k % 3 == 0;
			(hot ? g.Flat("Glows:ingots") : g.Flat("Props:hall")).Box(at + glm::vec3(0, 0.55f, 0), { 0.8f, 0.55f, 1.6f }, Yaw(g.Random(-0.1f, 0.1f)), hot ? static_cast<int>(GlowEmber) : static_cast<int>(Slag));
		}

		for (int k = 0; k < 9; ++k)
		{
			const std::array<glm::vec2, 3> levels{ glm::vec2(0.68f, far - 0.4f - 2.0f), glm::vec2(4.6f, far - 3.4f - 0.6f), glm::vec2(8.94f, far - 5.6f - 1.4f) };
			const glm::vec2& level = levels[static_cast<std::size_t>(k % 3)];
			g.Flags.push_back({ g.Random(-wide, wide) * 0.93f, level.x, level.y, 0.0f });
		}
	}

} // namespace SuperStrikers::Grounds
