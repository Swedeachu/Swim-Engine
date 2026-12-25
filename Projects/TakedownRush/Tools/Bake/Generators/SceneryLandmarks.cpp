#include "Racing/CourseFile.h"
#include "Tools/Bake/Generators/SceneryLife.h"
#include "Tools/Bake/Generators/SceneryProps.h"
#include "Tools/Bake/Generators/SetPieceModels.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <map>

// The one-of-a-kind things a course file places ("landmarks"): what you steer by, and what
// moves. Local -Z is the front of everything here.
namespace TakedownRush
{

	namespace
	{
		const glm::vec3 Up(0, 1, 0);

		glm::mat3 Turn(float yaw)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), yaw, Up));
		}

		void Beam(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, float radius, int swatch, int sides = 6)
		{
			const glm::vec3 d = b - a;
			const float length = glm::length(d);

			if (length > 1e-3f)
			{
				m.Cylinder((a + b) * 0.5f, d / length, radius, length * 0.5f, sides, swatch, swatch);
			}
		}

		// A square lattice mast from `foot` half-width up to `top` half-width.
		void Lattice(FlatMesh& m, const glm::vec3& base, const glm::mat3& r, float height, float foot, float top, float thick, int swatch, int bays)
		{
			const auto corner = [&](int k, float t)
			{
				const float half = glm::mix(foot, top, std::pow(t, 0.75f));
				const float sx = k == 0 || k == 3 ? -1.0f : 1.0f;
				const float sz = k < 2 ? -1.0f : 1.0f;
				return base + r * glm::vec3(sx * half, height * t, sz * half);
			};

			for (int bay = 0; bay < bays; ++bay)
			{
				const float t0 = static_cast<float>(bay) / static_cast<float>(bays);
				const float t1 = static_cast<float>(bay + 1) / static_cast<float>(bays);

				for (int k = 0; k < 4; ++k)
				{
					const int next = (k + 1) % 4;
					Beam(m, corner(k, t0), corner(k, t1), thick, swatch);
					Beam(m, corner(k, t0), corner(next, t1), thick * 0.55f, swatch, 4);
					Beam(m, corner(next, t0), corner(k, t1), thick * 0.55f, swatch, 4);
					Beam(m, corner(k, t1), corner(next, t1), thick * 0.6f, swatch, 4);
				}
			}
		}

		struct Builder
		{
			PropSink& S;

			float Lowest(const glm::vec3& p, float radius) const
			{
				float low = S.Ground(p.x, p.z);

				for (int k = 0; k < 8; ++k)
				{
					const float a = static_cast<float>(k) * 0.785f;
					low = std::min(low, S.Ground(p.x + std::cos(a) * radius, p.z + std::sin(a) * radius));
				}

				return low;
			}

			// A level place to stand on: a round footing from the highest ground under it down into the
			// lowest. Returns its top.
			glm::vec3 Stand(glm::vec3 p, float radius, int swatch = EnvConcrete) const
			{
				float high = S.Ground(p.x, p.z);

				for (int k = 0; k < 8; ++k)
				{
					const float a = static_cast<float>(k) * 0.785f;
					high = std::max(high, S.Ground(p.x + std::cos(a) * radius, p.z + std::sin(a) * radius));
				}

				const float low = Lowest(p, radius) - 1.0f;
				p.y = high + 0.3f;
				S.Flat(p).Cylinder({ p.x, (p.y + low) * 0.5f, p.z }, Up, radius, (p.y - low) * 0.5f, 24, swatch, swatch);
				return p;
			}

			void Ferris(const CourseLandmark& mark) const
			{
				const float radius = 27.0f * mark.Size;
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, radius * 0.5f);
				const glm::vec3 hub = p + Up * (radius + 6.0f);
				FlatMesh& m = S.Flat(p);

				for (const float z : { -3.2f, 3.2f })
				{
					for (const float x : { -0.42f, 0.42f })
					{
						Beam(m, p + r * glm::vec3(x * radius, 0, z * 1.6f), hub + r * glm::vec3(0, 0, z), 0.55f, EnvWhitePaint, 10);
					}
				}

				Beam(m, hub - r * glm::vec3(0, 0, 3.6f), hub + r * glm::vec3(0, 0, 3.6f), 0.9f, EnvMetalDark, 14);
				SceneryMover wheel;
				wheel.Name = "Ferris wheel";
				wheel.At = hub;
				wheel.Yaw = glm::radians(mark.Yaw);
				wheel.Axis = { 0, 0, 1 };
				wheel.Spin = 0.14f;
				constexpr int spokes = 20;
				const int lights[] = { EnvNeonPink, EnvNeonCyan, EnvNeonYellow, EnvSignLight };

				for (int k = 0; k < spokes; ++k)
				{
					const auto at = [&](float turn, float length) { return glm::vec3(std::cos(turn) * length, std::sin(turn) * length, 0.0f); };
					const float a = glm::two_pi<float>() * static_cast<float>(k) / spokes;
					const float b = glm::two_pi<float>() * static_cast<float>(k + 1) / spokes;

					for (const float z : { -1.9f, 1.9f })
					{
						const glm::vec3 dz(0, 0, z);
						Beam(wheel.Mesh, dz * 0.6f, at(a, radius) + dz, 0.1f, EnvWhitePaint, 5);
						Beam(wheel.Mesh, at(a, radius) + dz, at(b, radius) + dz, 0.2f, EnvWhitePaint, 6);
						Beam(wheel.Mesh, at(a, radius * 0.72f) + dz * 0.9f, at(b, radius * 0.72f) + dz * 0.9f, 0.1f, EnvWhitePaint, 5);
						// Tubes of light along every spoke and the rim.
						Beam(wheel.Mesh, at(a, radius * 0.15f) + dz * 1.12f, at(a, radius * 0.95f) + dz * 1.12f, 0.09f, lights[k % 4], 4);
						Beam(wheel.Mesh, at(a, radius + 0.35f) + dz, at(b, radius + 0.35f) + dz, 0.11f, lights[(k / 5) % 4], 4);
					}

					Beam(wheel.Mesh, at(a, radius) - glm::vec3(0, 0, 1.9f), at(a, radius) + glm::vec3(0, 0, 1.9f), 0.12f, EnvMetalDark, 6);
					const int paint[] = { EnvContainer0, EnvContainer1, EnvContainer3, EnvContainer2 };
					wheel.Mesh.Cylinder(at(a, radius + 1.6f), { 0, 0, 1 }, 1.35f, 1.3f, 10, paint[k % 4], EnvGlassDark);
				}

				S.Move(std::move(wheel));
				S.Light(hub, { 1.0f, 0.5f, 0.8f }, 3000.0f, 45.0f);
			}

			void Tower(const CourseLandmark& mark) const
			{
				const float h = 120.0f * mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 11.0f);
				FlatMesh& m = S.Flat(p);
				// A television tower: a flared shaft, the round deck and a red and white mast.
				m.Lathe({ { 9.0f, 0.0f }, { 5.2f, h * 0.08f }, { 3.4f, h * 0.25f }, { 2.6f, h * 0.6f } }, 24, EnvConcrete, p);
				m.Lathe({ { 2.6f, h * 0.585f }, { 9.5f, h * 0.62f }, { 11.0f, h * 0.64f }, { 11.0f, h * 0.655f } }, 28, EnvMetal, p);
				m.Lathe({ { 11.05f, h * 0.655f }, { 11.05f, h * 0.68f } }, 28, EnvWindowWarm, p);
				m.Lathe({ { 11.0f, h * 0.678f }, { 11.3f, h * 0.68f }, { 10.0f, h * 0.7f }, { 4.0f, h * 0.73f }, { 1.0f, h * 0.765f } }, 28, EnvMetal, p);
				m.Lathe({ { 11.0f, h * 0.667f }, { 11.35f, h * 0.668f }, { 11.35f, h * 0.672f }, { 11.0f, h * 0.673f } }, 28, EnvNeonCyan, p);

				for (int k = 0; k < 6; ++k)
				{
					m.Cylinder(p + Up * (h * (0.78f + 0.04f * static_cast<float>(k))), Up, 1.1f - 0.14f * static_cast<float>(k), h * 0.0205f, 12, k % 2 ? EnvWhitePaint : EnvRedPaint,
						k % 2 ? EnvWhitePaint : EnvRedPaint);
				}

				m.Box(p + Up * (h * 1.0005f + 0.45f), glm::vec3(0.5f), glm::mat3(1.0f), EnvBeacon);
			}

			void Obelisk(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 14.0f * s);
				FlatMesh& m = S.Flat(p);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw + 45.0f));
				m.Box(p + Up * 0.6f, glm::vec3(8.0f * s, 0.6f, 8.0f * s), r, EnvStucco);
				m.Box(p + Up * 2.0f, glm::vec3(4.4f * s, 1.4f, 4.4f * s), r, EnvStucco);
				m.Cone(p + Up * 3.3f, Up, 3.6f * s, 2.2f * s, 34.0f * s, 4, EnvStucco);
				m.Cone(p + Up * (3.3f + 34.0f * s), Up, 2.2f * s, 0.0f, 3.6f * s, 4, EnvChevronYellow);

				for (int k = 0; k < 16; ++k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / 16.0f;
					m.Cylinder(p + glm::vec3(std::cos(a) * 12.5f * s, 0.85f, std::sin(a) * 12.5f * s), Up, 0.16f, 1.05f, 8, EnvMetalDark, EnvLampHead);
				}

				S.Light(p + Up * 8.0f, { 1.0f, 0.8f, 0.5f }, 2500.0f, 35.0f);
			}

			void WaterTower(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 7.0f * s);
				FlatMesh& m = S.Flat(p);
				Lattice(m, p, Turn(glm::radians(mark.Yaw)), 21.0f * s, 5.0f * s, 3.6f * s, 0.24f, EnvMetalDark, 4);
				m.Lathe({ { 0.4f, 18.0f * s }, { 4.6f * s, 20.5f * s }, { 5.4f * s, 22.5f * s }, { 5.4f * s, 28.0f * s }, { 5.9f * s, 28.1f * s }, { 3.2f * s, 30.6f * s }, { 0.0f, 31.6f * s } }, 22,
					EnvRust, p);
				m.Lathe({ { 5.46f * s, 24.4f * s }, { 5.46f * s, 26.4f * s } }, 22, EnvWhitePaint, p);
				m.Cylinder(p + Up * (9.0f * s), Up, 0.45f, 9.0f * s, 10, EnvRustDark, EnvRustDark);
			}

			void Lighthouse(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				glm::vec3 p(mark.At.x, 0, mark.At.y);
				p.y = std::max(S.Ground(p.x, p.z), S.WaterLevel ? S.WaterLevel(p.x, p.z) : -1e9f);
				FlatMesh& m = S.Flat(p);
				// On its own rock when it stands in the sea.
				const float bed = Lowest(p, 14.0f * s) - 2.0f;
				m.Cone({ p.x, bed, p.z }, Up, 21.0f * s, 9.0f * s, p.y + 3.0f - bed, 11, EnvRock);
				p.y += 3.0f;
				m.Cylinder(p + Up * 0.4f, Up, 8.0f * s, 0.9f, 20, EnvConcrete, EnvConcrete);
				constexpr int bands = 6;

				for (int k = 0; k < bands; ++k)
				{
					const auto radius = [&](int i) { return glm::mix(4.2f, 2.6f, static_cast<float>(i) / bands) * s; };
					m.Lathe({ { radius(k), 1.2f + 4.6f * s * static_cast<float>(k) }, { radius(k + 1), 1.2f + 4.6f * s * static_cast<float>(k + 1) } }, 24, k % 2 ? EnvRedPaint : EnvWhitePaint, p);
				}

				const float top = 1.2f + 4.6f * s * bands;
				m.Cylinder(p + Up * (top + 0.2f), Up, 3.9f * s, 0.25f, 24, EnvMetalDark, EnvMetalDark);
				m.Lathe({ { 1.9f * s, top + 0.4f }, { 1.9f * s, top + 3.4f * s } }, 12, EnvGlassDark, p);
				m.Cone(p + Up * (top + 3.4f * s), Up, 2.5f * s, 0.1f, 2.0f * s, 14, EnvRedPaint);
				SceneryMover lamp;
				lamp.Name = "Lighthouse lamp";
				lamp.At = p + Up * (top + 1.9f * s);
				lamp.Spin = 1.1f;
				lamp.Mesh.Box({ 0, 0, 0 }, { 0.5f * s, 0.7f * s, 2.0f * s }, glm::mat3(1.0f), EnvSignLight);
				S.Move(std::move(lamp));
				S.Light(p + Up * (top + 1.9f * s), { 1.0f, 0.95f, 0.8f }, 6000.0f, 80.0f);
			}

			static void Hull(FlatMesh& m, float length, float beam, float depth, int paint)
			{
				// Sections from stern to bow, waterline at 0.
				std::vector<std::vector<glm::vec3>> sections;

				for (int k = 0; k <= 12; ++k)
				{
					const float t = static_cast<float>(k) / 12.0f;
					const float z = length * (0.5f - t);
					const float wide = beam * 0.5f * (t > 0.7f ? std::sqrt(std::max(1.0f - std::pow((t - 0.7f) / 0.3f, 2.0f), 0.0004f)) : 0.9f + 0.1f * std::min(t * 5.0f, 1.0f));
					const float deck = depth * (1.0f + 0.35f * std::max(t - 0.75f, 0.0f) * 4.0f);
					const float rake = t > 0.7f ? (t - 0.7f) * length * 0.12f : 0.0f;
					sections.push_back({ { -wide, deck, z - rake }, { -wide * 0.9f, 0.0f, z }, { -wide * 0.6f, -2.0f, z }, { wide * 0.6f, -2.0f, z }, { wide * 0.9f, 0.0f, z }, { wide, deck, z - rake } });
				}

				m.Loft(sections, paint, true, true);
			}

			static void Freighter(FlatMesh& m, float s, std::uint32_t seed)
			{
				const float length = 110.0f * s;
				const float beam = 17.0f * s;
				const float deck = 7.0f * s;
				const glm::mat3 one(1.0f);
				Hull(m, length, beam, deck, seed % 2 ? EnvContainer1 : EnvRust);
				m.Box({ 0, 0.4f, 0 }, { beam * 0.46f, 0.6f, length * 0.42f }, one, EnvRedPaint);

				// Containers in bays, some gone.
				for (int bay = 0; bay < 9; ++bay)
				{
					for (int row = -2; row <= 2; ++row)
					{
						const std::uint32_t pick = (seed + static_cast<std::uint32_t>(bay * 7 + row * 13 + 40)) * 2654435761u >> 20;
						const int stack = 1 + static_cast<int>(pick % 4u);

						for (int k = 0; k < stack; ++k)
						{
							m.Box({ static_cast<float>(row) * 3.1f * s, deck + (1.4f + 2.7f * static_cast<float>(k)) * s, (-38.0f + 7.6f * static_cast<float>(bay)) * s },
								glm::vec3(1.45f, 1.3f, 3.6f) * s, one, EnvContainer0 + static_cast<int>((pick + static_cast<std::uint32_t>(k) * 3u) % 5u));
						}
					}
				}

				// The house aft, bridge wings, funnel, masts.
				const float aft = length * 0.36f;
				m.Box({ 0, deck + 7.5f * s, aft }, glm::vec3(6.6f, 7.5f, 5.0f) * s, one, EnvWhitePaint);

				for (int k = 0; k < 5; ++k)
				{
					m.Box({ 0, deck + (3.0f + 2.7f * static_cast<float>(k)) * s, aft }, glm::vec3(6.66f, 0.45f, 5.06f) * s, one, EnvWindowWarm);
				}

				m.Box({ 0, deck + 15.8f * s, aft - 1.0f * s }, glm::vec3(8.6f, 1.0f, 3.0f) * s, one, EnvWhitePaint);
				m.Box({ 0, deck + 15.9f * s, aft - 4.02f * s }, glm::vec3(8.2f, 0.5f, 0.05f) * s, one, EnvGlassDark);
				m.Cylinder({ 0, deck + 18.0f * s, aft + 7.5f * s }, Up, 2.0f * s, 5.0f * s, 14, EnvRedPaint, EnvBlackPaint);
				Beam(m, { 0, deck, -length * 0.42f }, { 0, deck + 13.0f * s, -length * 0.42f }, 0.3f * s, EnvCraneYellow);
				m.Box({ 0, deck + 21.0f * s, aft }, glm::vec3(0.35f) * s, one, EnvBeacon);
			}

			static void Yacht(FlatMesh& m, float s)
			{
				Hull(m, 24.0f * s, 6.0f * s, 2.3f * s, EnvWhitePaint);
				const glm::mat3 one(1.0f);
				m.Box({ 0, 3.4f * s, 2.0f * s }, glm::vec3(2.3f, 1.1f, 6.0f) * s, one, EnvWhitePaint);
				m.Box({ 0, 3.6f * s, 1.0f * s }, glm::vec3(2.34f, 0.5f, 5.6f) * s, one, EnvGlassDark);
				m.Box({ 0, 5.1f * s, 3.0f * s }, glm::vec3(1.9f, 0.6f, 3.4f) * s, one, EnvWhitePaint);
				Beam(m, { 0, 5.5f * s, 3.5f * s }, { 0, 9.0f * s, 4.5f * s }, 0.12f, EnvMetal);
			}

			void AtSea(const CourseLandmark& mark, bool yacht) const
			{
				SceneryMover ship;
				ship.Name = yacht ? "Yacht" : "Ship";
				ship.Yaw = glm::radians(mark.Yaw);
				ship.Path = mark.Path;
				ship.Speed = mark.Speed;
				ship.At = { mark.At.x, S.WaterLevel ? S.WaterLevel(mark.At.x, mark.At.y) : 0.0f, mark.At.y };
				ship.Bob = yacht ? 0.25f : 0.1f;

				if (yacht)
				{
					Yacht(ship.Mesh, mark.Size);
				}
				else
				{
					Freighter(ship.Mesh, mark.Size, static_cast<std::uint32_t>(std::abs(mark.At.x) + mark.Size * 10.0f + mark.Speed));
				}

				S.Move(std::move(ship));
			}

			void GantryCrane(const CourseLandmark& mark) const
			{
				// A ship-to-shore crane: portal legs, the boom out over the water, stays from an A-frame.
				const glm::vec3 p(mark.At.x, S.Ground(mark.At.x, mark.At.y), mark.At.y);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				const float h = 34.0f * mark.Size;
				const auto at = [&](float x, float y, float z) { return p + r * glm::vec3(x, y, z); };

				for (const float x : { -9.0f, 9.0f })
				{
					for (const float z : { -8.0f, 8.0f })
					{
						const float foot = S.Ground(at(x, 0, z).x, at(x, 0, z).z) - p.y - 1.0f;
						m.Box(at(x, (h + foot) * 0.5f, z), { 0.75f, (h - foot) * 0.5f, 0.75f }, r, EnvCraneYellow);
						m.Box(at(x, 0.6f, z), { 1.0f, 0.7f, 2.4f }, r, EnvMetalDark);
					}

					m.Box(at(x, h * 0.42f, 0), { 0.5f, 0.7f, 8.0f }, r, EnvCraneYellow);
					Beam(m, at(x, h * 0.42f, -8.0f), at(x, h, 8.0f), 0.3f, EnvCraneYellow);
					Beam(m, at(x * 0.45f, h + 1.0f, -8.0f), at(0, h + 17.0f, -3.0f), 0.5f, EnvCraneYellow);
				}

				for (const float z : { -8.0f, 8.0f })
				{
					m.Box(at(0, h, z), { 9.7f, 0.9f, 0.7f }, r, EnvCraneYellow);
				}

				for (const float x : { -2.4f, 2.4f })
				{
					m.Box(at(x, h + 1.4f, -18.0f), { 0.5f, 1.1f, 40.0f }, r, EnvCraneYellow);
					Beam(m, at(0, h + 17.0f, -3.0f), at(x, h + 2.4f, -52.0f), 0.18f, EnvMetalDark);
					Beam(m, at(0, h + 17.0f, -3.0f), at(x, h + 2.4f, -28.0f), 0.18f, EnvMetalDark);
					Beam(m, at(0, h + 17.0f, -3.0f), at(x, h + 2.4f, 20.0f), 0.18f, EnvMetalDark);
				}

				m.Box(at(0, h + 4.0f, 14.0f), { 3.6f, 2.0f, 5.0f }, r, EnvWhitePaint);
				m.Box(at(0, h - 1.0f, -30.0f), { 2.05f, 1.4f, 1.5f }, r, EnvWhitePaint);
				m.Box(at(0, h + 17.6f, -3.0f), glm::vec3(0.5f), r, EnvBeacon);

				for (const float x : { -0.9f, 0.9f })
				{
					Beam(m, at(x, h, -30.0f), at(x, h * 0.45f, -30.0f), 0.05f, EnvBlackPaint, 3);
				}

				m.Box(at(0, h * 0.45f - 1.28f, -30.0f), { 1.25f, 1.3f, 6.0f }, r, EnvContainer0);
				S.Light(at(0, h * 0.4f, -6.0f), { 1.0f, 0.85f, 0.6f }, 4000.0f, 45.0f);
			}

			void Turbine(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 5.0f * s);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				const float h = 62.0f * s;
				m.Cone(p, Up, 2.2f * s, 1.2f * s, h, 18, EnvWhitePaint);
				m.Box(p + Up * (h + 1.0f) + r * glm::vec3(0, 0, 1.2f * s), glm::vec3(1.5f, 1.5f, 4.2f) * s, r, EnvWhitePaint);
				SceneryMover rotor;
				rotor.Name = "Turbine";
				rotor.At = p + Up * (h + 1.0f) + r * glm::vec3(0, 0, -3.6f * s);
				rotor.Yaw = glm::radians(mark.Yaw);
				rotor.Axis = { 0, 0, 1 };
				rotor.Spin = 1.1f;
				rotor.Mesh.Cylinder({ 0, 0, 0 }, { 0, 0, 1 }, 1.3f * s, 1.2f * s, 14, EnvWhitePaint, EnvWhitePaint);

				for (int k = 0; k < 3; ++k)
				{
					const float a = static_cast<float>(k) * 2.0944f;
					const glm::vec3 along(std::cos(a), std::sin(a), 0);
					const glm::vec3 across(-std::sin(a), std::cos(a), 0);
					std::vector<std::vector<glm::vec3>> blade;

					for (int i = 0; i <= 6; ++i)
					{
						const float t = static_cast<float>(i) / 6.0f;
						const float chord = glm::mix(1.7f, 0.35f, t) * s * (i == 0 ? 0.5f : 1.0f);
						const glm::vec3 c = along * (1.0f + 31.0f * t) * s;
						const glm::vec3 thick(0, 0, 0.18f * s * (1.2f - t));
						blade.push_back({ c - across * chord * 0.35f - thick, c + across * chord * 0.65f, c - across * chord * 0.35f + thick });
					}

					rotor.Mesh.Loft(blade, EnvWhitePaint, true, true);
				}

				S.Move(std::move(rotor));
			}

			void Windmill(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 6.5f * s, EnvRock);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				m.Cone(p, Up, 5.0f * s, 3.8f * s, 12.0f * s, 18, EnvStucco);
				m.Cone(p + Up * (12.0f * s), Up, 4.4f * s, 0.3f, 4.0f * s, 18, EnvRoofTerracotta);
				m.Box(p + Up * 1.4f + r * glm::vec3(0, 0, -4.75f * s), { 0.8f, 1.4f, 0.2f }, r, EnvWoodDark);

				for (const float y : { 5.0f, 9.0f })
				{
					m.Box(p + Up * (y * s) + r * glm::vec3(0, 0, -4.4f * s), { 0.5f, 0.7f, 0.25f }, r, EnvGlassDark);
				}

				SceneryMover sails;
				sails.Name = "Windmill";
				sails.At = p + Up * (12.4f * s) + r * glm::vec3(0, 0, -4.9f * s);
				sails.Yaw = glm::radians(mark.Yaw);
				sails.Axis = { 0, 0, 1 };
				sails.Spin = 0.7f;

				for (int k = 0; k < 4; ++k)
				{
					const float a = static_cast<float>(k) * glm::half_pi<float>();
					const glm::vec3 along(std::cos(a), std::sin(a), 0);
					const glm::vec3 across(-std::sin(a), std::cos(a), 0);
					Beam(sails.Mesh, glm::vec3(0.0f), along * 10.0f * s, 0.14f, EnvWoodDark);

					for (int i = 0; i < 8; ++i)
					{
						const float d = (2.4f + static_cast<float>(i) * 0.98f) * s;
						Beam(sails.Mesh, along * d, along * d + across * 2.0f * s, 0.05f, EnvWood, 4);
					}

					const glm::vec3 c = along * 5.9f * s + across * 1.05f * s;
					sails.Mesh.Box(c + glm::vec3(0, 0, 0.06f), { 3.6f * s, 0.95f * s, 0.02f }, Basis(along, across), EnvWhitePaint);
				}

				S.Move(std::move(sails));
			}

			void Church(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 14.0f * s);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				const auto at = [&](float x, float y, float z) { return p + r * (glm::vec3(x, y, z) * s); };
				m.Box(at(0, 4.0f, 2.0f), glm::vec3(4.4f, 4.0f, 9.0f) * s, r, EnvWhitePaint);
				const glm::vec3 left = r * glm::vec3(-1, 1, 0);
				const glm::vec3 right = r * glm::vec3(1, 1, 0);
				const glm::vec3 under = -Up;
				m.Quad(at(-5.0f, 7.8f, -7.4f), at(-5.0f, 7.8f, 11.4f), at(0, 12.6f, 11.4f), at(0, 12.6f, -7.4f), EnvRoofDark, &left);
				m.Quad(at(-5.0f, 7.75f, -7.4f), at(-5.0f, 7.75f, 11.4f), at(0, 12.55f, 11.4f), at(0, 12.55f, -7.4f), EnvRoofDark, &under);
				m.Quad(at(5.0f, 7.8f, -7.4f), at(5.0f, 7.8f, 11.4f), at(0, 12.6f, 11.4f), at(0, 12.6f, -7.4f), EnvRoofDark, &right);
				m.Quad(at(5.0f, 7.75f, -7.4f), at(5.0f, 7.75f, 11.4f), at(0, 12.55f, 11.4f), at(0, 12.55f, -7.4f), EnvRoofDark, &under);

				for (const float z : { -7.0f, 11.0f })
				{
					const glm::vec3 out = r * glm::vec3(0, 0, z < 0.0f ? -1 : 1);
					m.Tri(at(-4.4f, 8.0f, z), at(4.4f, 8.0f, z), at(0, 12.4f, z), EnvWhitePaint, &out);
				}

				for (int k = 0; k < 4; ++k)
				{
					for (const float x : { -4.42f, 4.42f })
					{
						m.Box(at(x, 4.4f, -3.0f + 3.6f * static_cast<float>(k)), glm::vec3(0.05f, 1.6f, 0.55f) * s, r, EnvWindowWarm);
					}
				}

				m.Box(at(0, 10.0f, -9.0f), glm::vec3(2.6f, 10.0f, 2.6f) * s, r, EnvWhitePaint);
				m.Box(at(0, 20.1f, -9.0f), glm::vec3(2.9f, 0.25f, 2.9f) * s, r, EnvConcrete);
				m.Cone(at(0, 20.3f, -9.0f), Up, 3.6f * s, 0.05f, 14.0f * s, 8, EnvRoofDark);
				m.Box(at(0, 35.3f, -9.0f), glm::vec3(0.1f, 1.1f, 0.1f) * s, r, EnvChevronYellow);
				m.Box(at(0, 35.6f, -9.0f), glm::vec3(0.6f, 0.1f, 0.1f) * s, r, EnvChevronYellow);

				for (const float z : { -11.64f, -6.36f })
				{
					m.Cylinder(at(0, 17.0f, z), r * glm::vec3(0, 0, 1), 1.3f * s, 0.06f, 20, EnvBlackPaint, EnvWhitePaint);
					m.Box(at(0, 17.4f, z + (z < -9.0f ? -0.09f : 0.09f)), glm::vec3(0.08f, 0.5f, 0.02f) * s, r, EnvBlackPaint);
				}

				m.Box(at(0, 1.6f, -11.66f), glm::vec3(0.9f, 1.6f, 0.06f) * s, r, EnvWoodDark);
			}

			void Castle(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				glm::vec3 p(mark.At.x, 0, mark.At.y);
				const float half = 22.0f * s;
				const float low = Lowest(p, half * 1.4f) - 2.0f;
				p.y = S.Ground(p.x, p.z);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				const float base = low - p.y;
				const auto merlons = [&](const glm::vec3& a, const glm::vec3& b)
				{
					const int count = std::max(2, static_cast<int>(glm::length(b - a) / 2.4f));

					for (int k = 0; k <= count; ++k)
					{
						m.Box(glm::mix(a, b, static_cast<float>(k) / static_cast<float>(count)) + Up * 0.6f, { 0.6f, 0.6f, 0.6f }, r, EnvRock);
					}
				};
				const float wall = 9.0f * s;
				const glm::vec3 corners[4] = { { -half, 0, -half }, { half, 0, -half }, { half, 0, half }, { -half, 0, half } };

				for (int k = 0; k < 4; ++k)
				{
					const glm::vec3 a = corners[k];
					const glm::vec3 b = corners[(k + 1) % 4];
					const glm::vec3 mid = (a + b) * 0.5f;
					const bool alongX = k % 2 == 0;
					m.Box(p + r * glm::vec3(mid.x, (wall + base) * 0.5f, mid.z), { alongX ? half : 1.1f, (wall - base) * 0.5f, alongX ? 1.1f : half }, r, EnvRock);
					merlons(p + r * (a + Up * wall), p + r * (b + Up * wall));
					const float tall = (k == 2 ? 24.0f : 14.0f) * s;
					m.Cylinder(p + r * glm::vec3(a.x, (tall + base) * 0.5f, a.z), Up, 4.2f * s, (tall - base) * 0.5f, 18, EnvRock, EnvRock);
					m.Cylinder(p + r * (a + Up * tall), Up, 4.8f * s, 0.8f, 18, EnvRock, EnvConcreteDark);
					m.Cone(p + r * (a + Up * (tall + 0.8f)), Up, 4.6f * s, 0.1f, 6.0f * s, 18, EnvRoofTerracotta);
				}

				m.Box(p + r * glm::vec3(0, (18.0f * s + base) * 0.5f, 6.0f * s), { 8.0f * s, (18.0f * s - base) * 0.5f, 7.0f * s }, r, EnvRock);

				for (int k = 0; k < 6; ++k)
				{
					m.Box(p + r * (glm::vec3(-5.0f + 5.0f * static_cast<float>(k % 3), 10.0f + 4.5f * static_cast<float>(k / 3), -1.05f) * s), glm::vec3(0.5f, 1.1f, 0.06f) * s, r, EnvWindowWarm);
				}

				merlons(p + r * glm::vec3(-8.0f * s, 18.0f * s, -1.0f * s), p + r * glm::vec3(8.0f * s, 18.0f * s, -1.0f * s));
				Beam(m, p + r * glm::vec3(0, 18.0f * s, 6.0f * s), p + r * glm::vec3(0, 27.0f * s, 6.0f * s), 0.12f, EnvMetalDark);
				m.Box(p + r * glm::vec3(1.8f * s, 25.6f * s, 6.0f * s), glm::vec3(1.7f, 1.1f, 0.03f) * s, r, EnvAccent);
			}

			void GasStation(const CourseLandmark& mark) const
			{
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 17.0f, EnvRoofDark);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				const auto at = [&](float x, float y, float z) { return p + r * glm::vec3(x, y, z); };
				m.Box(at(0, 5.4f, -5.0f), { 9.0f, 0.55f, 5.5f }, r, EnvWhitePaint);
				m.Box(at(0, 5.4f, -5.0f), { 9.06f, 0.2f, 5.56f }, r, EnvAccent);
				m.Box(at(0, 4.82f, -5.0f), { 7.0f, 0.04f, 3.6f }, r, EnvSignLight);

				for (const float x : { -5.0f, 5.0f })
				{
					m.Box(at(x, 2.5f, -5.0f), { 0.3f, 2.5f, 0.3f }, r, EnvWhitePaint);

					for (const float z : { -6.8f, -3.2f })
					{
						m.Box(at(x, 0.95f, z), { 0.45f, 0.95f, 0.35f }, r, EnvRedPaint);
						m.Box(at(x, 1.45f, z - 0.36f), { 0.3f, 0.2f, 0.02f }, r, EnvSignLight);
					}
				}

				m.Box(at(0, 2.0f, 7.0f), { 9.0f, 2.0f, 4.0f }, r, EnvWhitePaint);
				m.Box(at(0, 1.7f, 2.96f), { 7.6f, 1.3f, 0.05f }, r, EnvWindowWarm);
				m.Box(at(0, 4.2f, 7.0f), { 9.4f, 0.25f, 4.4f }, r, EnvRedPaint);
				// The sign everyone sees from a mile away.
				m.Cylinder(at(-12.0f, 9.0f, -9.0f), Up, 0.4f, 9.0f, 10, EnvMetalDark, EnvMetalDark);
				m.Box(at(-12.0f, 19.5f, -9.0f), { 4.4f, 2.3f, 0.35f }, r, EnvMetalDark);
				S.Board(at(-12.0f, 19.5f, -9.0f), r * glm::vec3(0, 0, -1), 4.2f, 2.1f, 5);
				S.Board(at(-12.0f, 19.5f, -9.0f), r * glm::vec3(0, 0, 1), 4.2f, 2.1f, 5);

				for (const float x : { -4.44f, 4.44f })
				{
					m.Box(at(-12.0f + x, 19.5f, -9.0f), { 0.08f, 2.5f, 0.42f }, r, EnvNeonPink);
				}

				S.Light(at(0, 4.4f, -5.0f), { 1.0f, 0.95f, 0.85f }, 420.0f, 22.0f);
			}

			void Pagoda(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 12.0f * s);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				m.Box(p + Up * 0.8f, { 9.5f * s, 0.8f, 9.5f * s }, r, EnvConcrete);
				float y = 1.6f;
				float half = 6.6f * s;

				for (int t = 0; t < 7; ++t)
				{
					const float storey = (4.2f - 0.25f * static_cast<float>(t)) * s;
					// Up into its roof.
					m.Box(p + Up * (y + (storey + s) * 0.5f), { half, (storey + s) * 0.5f, half }, r, EnvRedPaint);

					for (int f = 0; f < 4; ++f)
					{
						const glm::mat3 rf = r * Turn(glm::half_pi<float>() * static_cast<float>(f));

						for (const float x : { -0.55f, 0.0f, 0.55f })
						{
							m.Box(p + rf * glm::vec3(x * half, y + storey * 0.52f, -half - 0.03f), { half * 0.2f, storey * 0.3f, 0.04f }, rf, EnvWindowWarm);
						}

						// The eaves: a skirt of tiles turned up at the corners, lit along the edge.
						const float wide = half + 2.1f * s;
						const float eave = y + storey - 0.2f * s;
						const glm::vec3 out = rf * glm::vec3(0, 1, -0.6f);
						const glm::vec3 a = p + rf * glm::vec3(-wide, eave + 0.7f * s, -wide);
						const glm::vec3 b = p + rf * glm::vec3(0, eave, -wide * 0.98f);
						const glm::vec3 c = p + rf * glm::vec3(wide, eave + 0.7f * s, -wide);
						const glm::vec3 d = p + rf * glm::vec3(half * 0.7f, eave + 1.7f * s, -half * 0.7f);
						const glm::vec3 e = p + rf * glm::vec3(-half * 0.7f, eave + 1.7f * s, -half * 0.7f);
						const glm::vec3 mid = (d + e) * 0.5f;
						m.Quad(a, b, mid, e, EnvRoofGreen, &out);
						m.Quad(b, c, d, mid, EnvRoofGreen, &out);
						const glm::vec3 under = -out;
						m.Quad(a, b, mid, e, EnvWoodDark, &under);
						m.Quad(b, c, d, mid, EnvWoodDark, &under);
						Beam(m, a, b, 0.09f * s, EnvLantern, 4);
						Beam(m, b, c, 0.09f * s, EnvLantern, 4);
					}

					y += storey + 0.9f * s;
					half *= 0.87f;
				}

				m.Cylinder(p + Up * (y + 3.0f * s), Up, 0.22f * s, 4.0f * s, 8, EnvChevronYellow, EnvChevronYellow);

				for (int k = 0; k < 5; ++k)
				{
					m.Cylinder(p + Up * (y + (1.0f + static_cast<float>(k)) * s), Up, (0.9f - 0.12f * static_cast<float>(k)) * s, 0.1f * s, 12, EnvChevronYellow, EnvChevronYellow);
				}

				S.Light(p + Up * (9.0f * s) - r * glm::vec3(0, 0, 13.0f * s), { 1.0f, 0.4f, 0.2f }, 3000.0f, 40.0f);
			}

			// A dragon of light, coiling over a square.
			void Dragon(const CourseLandmark& mark) const
			{
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 9.0f);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				const auto body = [&](float t)
				{
					const float a = t * 11.0f;
					const float reach = 7.0f * (1.0f - 0.35f * t);
					return p + r * glm::vec3(std::cos(a) * reach, 3.0f + 21.0f * t + std::sin(a * 1.6f), std::sin(a) * reach);
				};
				constexpr int steps = 90;

				for (int k = 0; k < steps; ++k)
				{
					const float t = static_cast<float>(k) / steps;
					const glm::vec3 a = body(t);
					const glm::vec3 b = body(t + 1.0f / steps);
					Beam(m, a, b, 0.55f * std::min(1.0f, t * 6.0f + 0.2f), k % 6 < 3 ? EnvLantern : EnvNeonYellow, 8);

					if (k % 3 == 0)
					{
						m.Cone(a + Up * (0.4f * std::min(1.0f, t * 6.0f + 0.2f)), Up, 0.35f, 0.0f, 1.1f, 4, EnvNeonYellow);
					}

					if (k % 11 == 5)
					{
						Beam(m, glm::vec3(p.x, a.y, p.z), a, 0.09f, EnvMetalDark, 5); // What holds it to the mast.
					}
				}

				const glm::vec3 head = body(1.0f);
				const glm::vec3 ahead = glm::normalize(body(1.0f) - body(0.98f));
				const glm::mat3 h = Basis(glm::cross(ahead, Up), Up);
				m.Box(head + ahead * 1.0f, { 1.0f, 0.8f, 1.5f }, h, EnvLantern);
				m.Box(head + ahead * 2.8f - Up * 0.1f, { 0.6f, 0.4f, 0.9f }, h, EnvNeonYellow);

				for (const float x : { -0.7f, 0.7f })
				{
					Beam(m, head + h * glm::vec3(x, 0.7f, 0), head + h * glm::vec3(x * 2.4f, 2.8f, 0) - ahead * 1.6f, 0.12f, EnvNeonYellow, 5);
					m.Box(head + ahead * 1.9f + h * glm::vec3(x, 0.55f, 0), glm::vec3(0.22f), h, EnvNeonCyan);
				}

				Beam(m, p, p + Up * 23.0f, 0.35f, EnvMetalDark, 10);
				S.Light(p + Up * 9.0f, { 1.0f, 0.4f, 0.15f }, 4000.0f, 45.0f);
			}

			void Refinery(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 centre(mark.At.x, 0, mark.At.y);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				const auto spot = [&](float x, float z)
				{
					glm::vec3 q = centre + r * glm::vec3(x, 0, z) * s;
					q.y = S.Ground(q.x, q.z);
					return q;
				};
				// Distillation columns in a frame of pipes and decks, all lamps.
				const glm::vec3 columns[] = { { -14, 38, -6 }, { -5, 52, 4 }, { 5, 44, -5 }, { 14, 32, 6 }, { 22, 26, -4 } };

				for (const glm::vec3& c : columns)
				{
					const glm::vec3 p = spot(c.x, c.z);

					if (!S.Clear(p, 5.0f))
					{
						continue;
					}

					FlatMesh& m = S.Flat(p);
					const float h = c.y * s;
					m.Cylinder(p + Up * (h * 0.5f - 1.0f), Up, 1.9f * s, h * 0.5f + 1.0f, 18, EnvMetal, EnvMetalDark);
					m.Cone(p + Up * h, Up, 1.9f * s, 0.4f, 2.0f * s, 18, EnvMetal);

					for (float y = 6.0f; y < h; y += 7.0f)
					{
						m.Cylinder(p + Up * y, Up, 3.1f * s, 0.12f, 18, EnvMetalDark, EnvMetalDark);

						for (int k = 0; k < 8; ++k)
						{
							const float a = static_cast<float>(k) * 0.785f;
							Beam(m, p + glm::vec3(std::cos(a) * 3.0f * s, y, std::sin(a) * 3.0f * s), p + glm::vec3(std::cos(a) * 3.0f * s, y + 1.1f, std::sin(a) * 3.0f * s), 0.04f, EnvCraneYellow, 4);
						}

						m.Box(p + glm::vec3(3.0f * s, y + 0.9f, 0), glm::vec3(0.2f), glm::mat3(1.0f), static_cast<int>(y) % 2 ? EnvSodium : EnvLampHead);
					}

					Beam(m, p + glm::vec3(2.4f * s, 0, 0), p + glm::vec3(2.4f * s, h * 0.95f, 0), 0.25f * s, EnvRust, 8);
				}

				for (int k = 0; k + 1 < 5; ++k)
				{
					const glm::vec3 a = spot(columns[k].x, columns[k].z);
					const glm::vec3 b = spot(columns[k + 1].x, columns[k + 1].z);

					for (int i = 0; i < 4; ++i)
					{
						const glm::vec3 lift = Up * (5.0f + 3.4f * static_cast<float>(i)) + glm::vec3(0, 0, 0.8f * static_cast<float>(i));
						Beam(S.Flat(a), a + lift, b + lift, 0.32f * s, i % 2 ? EnvRust : EnvWhitePaint, 8);
					}
				}

				// Two chimneys and spheres of gas.
				for (const float x : { -26.0f, 32.0f })
				{
					const glm::vec3 p = spot(x, 14.0f);

					if (S.Clear(p, 5.0f))
					{
						FlatMesh& m = S.Flat(p);
						const float h = (x < 0.0f ? 70.0f : 58.0f) * s;
						m.Cone(p - Up * 1.0f, Up, 3.2f * s, 1.9f * s, h, 20, EnvConcrete);

						for (int k = 0; k < 3; ++k)
						{
							m.Cylinder(p + Up * (h * (0.8f + 0.07f * static_cast<float>(k))), Up, 2.25f * s, h * 0.017f, 20, k % 2 ? EnvWhitePaint : EnvRedPaint, EnvRedPaint);
						}

						m.Box(p + Up * (h - 0.6f), glm::vec3(0.5f), glm::mat3(1.0f), EnvBeacon);
					}
				}

				for (const float x : { -34.0f, -20.0f, 40.0f })
				{
					const glm::vec3 p = spot(x, -14.0f);

					if (S.Clear(p, 8.0f))
					{
						FlatMesh& m = S.Flat(p);
						const float radius = 5.4f * s;
						std::vector<glm::vec2> profile;

						for (int k = 0; k <= 14; ++k)
						{
							const float a = glm::pi<float>() * (static_cast<float>(k) / 14.0f - 0.5f);
							profile.push_back({ std::cos(a) * radius, std::sin(a) * radius });
						}

						m.Lathe(profile, 22, EnvWhitePaint, p + Up * (radius + 2.4f));

						for (int k = 0; k < 8; ++k)
						{
							const float a = static_cast<float>(k) * 0.785f;
							Beam(m, p + glm::vec3(std::cos(a) * radius, -1.0f, std::sin(a) * radius), p + glm::vec3(std::cos(a) * radius * 0.97f, radius + 2.4f, std::sin(a) * radius * 0.97f), 0.28f, EnvMetalDark);
						}
					}
				}

				S.Light(centre + Up * (S.Ground(centre.x, centre.z) + 18.0f), { 1.0f, 0.7f, 0.35f }, 6000.0f, 70.0f);
			}

			void Arch(const CourseLandmark& mark) const
			{
				// A natural arch of red rock.
				const float s = mark.Size;
				const glm::vec3 p(mark.At.x, 0, mark.At.y);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				const float ground = Lowest(p, 26.0f * s);
				std::vector<glm::vec3> spine;

				for (int k = 0; k <= 22; ++k)
				{
					const float a = glm::pi<float>() * static_cast<float>(k) / 22.0f;
					spine.push_back({ p.x + (r * glm::vec3(std::cos(a) * 23.0f * s, 0, 0)).x, ground - 4.0f + std::pow(std::max(std::sin(a), 0.0f), 0.7f) * 30.0f * s, p.z + (r * glm::vec3(std::cos(a) * 23.0f * s, 0, 0)).z });
				}

				std::vector<std::vector<glm::vec3>> sections;

				for (std::size_t k = 0; k < spine.size(); ++k)
				{
					const glm::vec3 along = glm::normalize(spine[std::min(k + 1, spine.size() - 1)] - spine[k > 0 ? k - 1 : 0]);
					const glm::vec3 side = r * glm::vec3(0, 0, 1);
					const glm::vec3 out = glm::cross(along, side);
					const float t = static_cast<float>(k) / static_cast<float>(spine.size() - 1);
					const float girth = (3.0f + 7.0f * std::pow(std::abs(t - 0.5f) * 2.0f, 1.6f)) * s;
					std::vector<glm::vec3> ring;

					for (int i = 0; i < 12; ++i)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(i) / 12.0f;
						const float lump = 1.0f + 0.16f * std::sin(a * 3.0f + static_cast<float>(k) * 0.9f) + 0.1f * std::sin(a * 5.0f - static_cast<float>(k) * 1.7f);
						ring.push_back(spine[k] + (out * std::cos(a) + side * std::sin(a) * 1.2f) * girth * lump);
					}

					sections.push_back(std::move(ring));
				}

				S.Flat(p).Loft(sections, EnvRock, true, true);
			}

			void Sawmill(const CourseLandmark& mark) const
			{
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 20.0f, EnvWoodDark);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				const auto at = [&](float x, float y, float z) { return p + r * glm::vec3(x, y, z); };
				m.Box(at(0, 3.0f, 4.0f), { 11.0f, 3.0f, 6.0f }, r, EnvWood);
				m.Box(at(0, 2.6f, -2.05f), { 6.0f, 2.2f, 0.08f }, r, EnvBlackPaint);
				const glm::vec3 front = r * glm::vec3(0, 1, -1);
				const glm::vec3 back = r * glm::vec3(0, 1, 1);
				m.Quad(at(-12.0f, 5.8f, -3.2f), at(12.0f, 5.8f, -3.2f), at(12.0f, 9.6f, 4.0f), at(-12.0f, 9.6f, 4.0f), EnvRust, &front);
				m.Quad(at(-12.0f, 5.8f, 11.2f), at(12.0f, 5.8f, 11.2f), at(12.0f, 9.6f, 4.0f), at(-12.0f, 9.6f, 4.0f), EnvRust, &back);

				for (const float x : { -11.0f, 11.0f })
				{
					const glm::vec3 out = r * glm::vec3(x, 0, 0);
					m.Tri(at(x, 6.0f, -2.0f), at(x, 6.0f, 10.0f), at(x, 9.4f, 4.0f), EnvWood, &out);
				}

				// Logs in piles, boards in stacks.
				for (int pile = 0; pile < 3; ++pile)
				{
					for (int row = 0; row < 4; ++row)
					{
						for (int k = 0; k < 6 - row; ++k)
						{
							const glm::vec3 c = at(-13.0f + 9.0f * static_cast<float>(pile), 0.45f + 0.78f * static_cast<float>(row), -14.0f + 0.92f * (static_cast<float>(k) + 0.5f * static_cast<float>(row)));
							m.Cylinder(c, r * glm::vec3(1, 0, 0), 0.46f, 3.6f, 9, EnvTrunk, EnvWood);
						}
					}
				}

				m.Cylinder(at(9.0f, 7.0f, 7.0f), Up, 0.6f, 7.0f, 12, EnvRust, EnvBlackPaint);
			}

			void FireTower(const CourseLandmark& mark) const
			{
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 5.0f);
				const glm::mat3 r = Turn(glm::radians(mark.Yaw));
				FlatMesh& m = S.Flat(p);
				Lattice(m, p, r, 24.0f, 3.6f, 2.2f, 0.2f, EnvWoodDark, 5);
				m.Box(p + Up * 24.2f, { 3.6f, 0.2f, 3.6f }, r, EnvWood);
				m.Box(p + Up * 25.8f, { 2.3f, 1.4f, 2.3f }, r, EnvWood);
				m.Box(p + Up * 26.1f, { 2.36f, 0.6f, 2.36f }, r, EnvWindowWarm);
				HipRoof(m, p + Up * 27.2f, r, 3.1f, 2.2f, EnvRoofDark);
			}

			void Stadium(const CourseLandmark& mark) const
			{
				const float s = mark.Size;
				const glm::vec3 p = Stand({ mark.At.x, 0, mark.At.y }, 44.0f * s);
				FlatMesh& m = S.Flat(p);
				m.Lathe({ { 42.0f * s, 0.0f }, { 47.0f * s, 14.0f * s }, { 49.0f * s, 22.0f * s }, { 34.0f * s, 24.5f * s } }, 40, EnvMetal, p);
				m.Lathe({ { 34.0f * s, 24.5f * s }, { 25.0f * s, 3.0f } }, 40, EnvConcreteDark, p);
				m.Lathe({ { 25.0f * s, 3.0f }, { 0.0f, 3.0f } }, 40, EnvLeafLight, p); // The pitch.
				m.Lathe({ { 47.4f * s, 14.2f * s }, { 47.8f * s, 15.6f * s } }, 40, EnvNeonCyan, p);
				m.Lathe({ { 48.8f * s, 21.5f * s }, { 49.2f * s, 21.6f * s }, { 49.2f * s, 22.4f * s }, { 48.0f * s, 22.5f * s } }, 40, EnvNeonPink, p);

				for (int k = 0; k < 40; ++k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / 40.0f;
					const glm::vec3 d(std::cos(a), 0, std::sin(a));
					Beam(m, p + d * 43.0f * s, p + d * 50.2f * s + Up * (22.0f * s), 0.4f, EnvWhitePaint, 6);
				}

				for (int k = 0; k < 4; ++k)
				{
					const float a = 0.785f + static_cast<float>(k) * glm::half_pi<float>();
					const glm::vec3 q = p + glm::vec3(std::cos(a), 0, std::sin(a)) * 50.0f * s;
					Beam(m, q, q + Up * (42.0f * s), 0.7f, EnvMetalDark, 10);
					m.Box(q + Up * (44.0f * s), { 4.0f, 2.4f, 0.4f }, Turn(-a + glm::half_pi<float>()), EnvSignLight);
					S.Light(q + Up * (42.0f * s), { 0.85f, 0.92f, 1.0f }, 9000.0f, 90.0f);
				}
			}

			// --- What flies ------------------------------------------------------------------------

			void Fly(const CourseLandmark& mark, SceneryMover&& mover) const
			{
				mover.Path = mark.Path;
				mover.Speed = mark.Speed;
				mover.Closed = true;
				S.Move(std::move(mover));
			}

			void Blimp(const CourseLandmark& mark) const
			{
				SceneryMover b;
				b.Name = "Blimp";
				b.Bob = 0.6f;
				std::vector<std::vector<glm::vec3>> sections;

				for (int k = 0; k <= 16; ++k)
				{
					const float t = static_cast<float>(k) / 16.0f;
					const float radius = std::max(8.0f * std::pow(std::max(std::sin(glm::pi<float>() * std::pow(t, 0.8f)), 0.0f), 0.6f), 0.05f);
					std::vector<glm::vec3> ring;

					for (int i = 0; i < 20; ++i)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(i) / 20.0f;
						ring.push_back({ std::cos(a) * radius, std::sin(a) * radius, -25.0f + 50.0f * t });
					}

					sections.push_back(std::move(ring));
				}

				b.Mesh.Loft(sections, EnvWhitePaint, true, true);
				const glm::mat3 one(1.0f);
				b.Mesh.Box({ 0, -8.6f, -3.0f }, { 1.5f, 1.2f, 5.0f }, one, EnvContainer1);
				b.Mesh.Box({ 0, -8.4f, -3.0f }, { 1.55f, 0.5f, 4.6f }, one, EnvWindowWarm);

				for (int k = 0; k < 4; ++k)
				{
					const glm::mat3 turn = glm::mat3(glm::rotate(glm::mat4(1.0f), 0.785f + static_cast<float>(k) * glm::half_pi<float>(), glm::vec3(0, 0, 1)));
					b.Mesh.Box(turn * glm::vec3(0, 7.0f, 20.0f), { 0.2f, 3.4f, 3.2f }, turn, EnvRedPaint);
				}

				// Rows of lamps along the belly: a moving sign.
				for (const float x : { -1.0f, 1.0f })
				{
					for (int k = 0; k < 14; ++k)
					{
						b.Mesh.Box({ x * 7.7f, -1.6f, -13.0f + 2.0f * static_cast<float>(k) }, { 0.12f, 0.9f, 0.7f }, one, k % 3 == 0 ? EnvNeonPink : k % 3 == 1 ? EnvNeonCyan : EnvNeonYellow);
					}
				}

				Fly(mark, std::move(b));
			}

			void Balloon(const CourseLandmark& mark) const
			{
				SceneryMover b;
				b.Name = "Balloon";
				b.Upright = true;
				b.Bob = 1.5f;
				const float s = mark.Size;
				constexpr int gores = 16;
				const int paint[] = { EnvContainer0, EnvContainer3, EnvWhitePaint, EnvContainer1 };

				for (int k = 0; k < gores; ++k)
				{
					const float a0 = glm::two_pi<float>() * static_cast<float>(k) / gores;
					const float a1 = glm::two_pi<float>() * static_cast<float>(k + 1) / gores;

					for (int i = 0; i < 12; ++i)
					{
						const auto at = [&](int row, float a)
						{
							const float t = static_cast<float>(row) / 12.0f;
							const float angle = glm::mix(-1.05f, 1.57f, t);
							const float radius = std::max(9.0f * std::cos(angle), 0.0f) * (angle < 0.0f ? 1.0f - 0.25f * angle * angle * 0.9f : 1.0f);
							return glm::vec3(std::cos(a) * radius, 14.0f + 9.8f * std::sin(angle), std::sin(a) * radius) * s;
						};
						const glm::vec3 a = at(i, a0);
						const glm::vec3 c = at(i + 1, a1);
						const glm::vec3 out = (a + c) * 0.5f - glm::vec3(0, 14.0f * s, 0);
						b.Mesh.Quad(a, at(i, a1), c, at(i + 1, a0), i == 5 || i == 6 ? paint[(k / 2 + 2) % 4] : paint[k % 4], &out);
					}

					if (k % 4 == 0)
					{
						Beam(b.Mesh, glm::vec3(std::cos(a0) * 1.0f, 1.2f, std::sin(a0) * 1.0f) * s, glm::vec3(std::cos(a0) * 3.4f, 5.5f, std::sin(a0) * 3.4f) * s, 0.04f, EnvWoodDark, 3);
					}
				}

				b.Mesh.Box(glm::vec3(0, 0.6f, 0) * s, glm::vec3(1.0f, 0.7f, 1.0f) * s, glm::mat3(1.0f), EnvWood);
				b.Mesh.Cone(glm::vec3(0, 2.6f, 0) * s, Up, 0.35f, 0.0f, 1.6f, 6, EnvFlame);
				Fly(mark, std::move(b));
			}

			void Helicopter(const CourseLandmark& mark) const
			{
				SceneryMover body;
				body.Name = "Helicopter";
				std::vector<std::vector<glm::vec3>> sections;
				const float radii[] = { 0.3f, 1.0f, 1.45f, 1.5f, 1.2f, 0.5f, 0.32f, 0.22f };
				const float along[] = { -4.0f, -3.2f, -1.8f, 0.2f, 1.6f, 3.0f, 5.5f, 8.5f };

				for (int k = 0; k < 8; ++k)
				{
					std::vector<glm::vec3> ring;

					for (int i = 0; i < 12; ++i)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(i) / 12.0f;
						ring.push_back({ std::cos(a) * radii[k], std::sin(a) * radii[k] + (k > 4 ? 0.7f : 0.0f), along[k] });
					}

					sections.push_back(std::move(ring));
				}

				body.Mesh.Loft(sections, EnvContainer1, true, true);
				const glm::mat3 one(1.0f);
				body.Mesh.Box({ 0, 0.45f, -2.5f }, { 1.2f, 0.55f, 0.9f }, one, EnvGlassDark);
				body.Mesh.Box({ 0, 1.7f, 0.0f }, { 0.5f, 0.4f, 1.1f }, one, EnvMetalDark);
				body.Mesh.Box({ 0, 1.6f, 8.5f }, { 0.08f, 1.2f, 0.5f }, one, EnvContainer1);
				body.Mesh.Box({ 0, -1.35f, -3.0f }, glm::vec3(0.25f), one, EnvSignLight);
				body.Mesh.Box({ 0, 2.8f, 8.5f }, glm::vec3(0.14f), one, EnvBeacon);

				for (const float x : { -1.1f, 1.1f })
				{
					Beam(body.Mesh, { x, -2.0f, -2.4f }, { x, -2.0f, 2.0f }, 0.08f, EnvMetalDark);
					Beam(body.Mesh, { x, -2.0f, -1.2f }, { x * 0.7f, -1.0f, -1.2f }, 0.06f, EnvMetalDark);
					Beam(body.Mesh, { x, -2.0f, 1.0f }, { x * 0.7f, -1.0f, 1.0f }, 0.06f, EnvMetalDark);
				}

				SceneryMover rotor;
				rotor.Name = "Rotor";
				rotor.Lift = 2.3f;
				rotor.Spin = 31.0f;
				rotor.Mesh.Box({ 0, 0, 0 }, { 6.2f, 0.04f, 0.2f }, one, EnvBlackPaint);
				rotor.Mesh.Box({ 0, 0, 0 }, { 0.2f, 0.04f, 6.2f }, one, EnvBlackPaint);
				Fly(mark, std::move(body));
				Fly(mark, std::move(rotor));
			}

			void Plane(const CourseLandmark& mark) const
			{
				SceneryMover b;
				b.Name = "Plane";
				const glm::mat3 one(1.0f);
				b.Mesh.Cylinder({ 0, 0, 0 }, { 0, 0, 1 }, 0.7f, 2.8f, 12, EnvRedPaint, EnvRedPaint);
				b.Mesh.Cone({ 0, 0, 2.8f }, { 0, 0, 1 }, 0.7f, 0.15f, 3.4f, 12, EnvRedPaint);
				b.Mesh.Box({ 0, 0.9f, -0.9f }, { 6.4f, 0.1f, 0.85f }, one, EnvWhitePaint);
				b.Mesh.Box({ 0, 0.1f, 5.6f }, { 2.1f, 0.07f, 0.5f }, one, EnvWhitePaint);
				b.Mesh.Box({ 0, 0.9f, 5.7f }, { 0.07f, 0.9f, 0.55f }, one, EnvRedPaint);
				b.Mesh.Box({ 0, 0.55f, -0.9f }, { 0.6f, 0.4f, 0.9f }, one, EnvGlassDark);
				Beam(b.Mesh, { 0, 0, 6.2f }, { 0, 0, 16.0f }, 0.04f, EnvBlackPaint, 3);

				// A banner in the breeze.
				for (int k = 0; k < 14; ++k)
				{
					const auto at = [](int i) { return glm::vec3(0.6f * std::sin(static_cast<float>(i) * 0.9f), 0.0f, 16.0f + 1.8f * static_cast<float>(i)); };
					const glm::vec3 h(0, 1.5f, 0);

					for (const float side : { -1.0f, 1.0f })
					{
						const glm::vec3 out(side, 0, 0);
						b.Mesh.Quad(at(k) - h, at(k + 1) - h, at(k + 1) + h, at(k) + h, k % 4 < 2 ? EnvAccent : EnvWhitePaint, &out);
					}
				}

				Fly(mark, std::move(b));
			}

			// --- Railways and cable cars -------------------------------------------------------------

			void Train(const CourseLandmark& mark, const Track& track) const
			{
				std::vector<glm::vec3> line = SmoothPath(mark.Path, false, 6.0f);

				if (line.size() < 2)
				{
					return;
				}

				// High enough over every road it crosses, level all the way.
				float under = 1e9f;
				float level = line.front().y;

				// Unless it runs through the gap of a jump: then its roof is just under the cars that
				// fly over it, and it comes out of one hillside and goes into the next.
				for (const TrackSample& s : track.Main().Samples)
				{
					for (const glm::vec3& p : line)
					{
						if ((s.Flags & TrackGap) && glm::length(glm::vec2(p.x - s.Position.x, p.z - s.Position.z)) < 6.0f)
						{
							under = std::min(under, s.Position.y - 5.6f);
						}
					}
				}

				for (const glm::vec3& p : line)
				{
					if (under < 1e8f)
					{
						level = under;
						break;
					}

					level = std::max(level, S.Ground(p.x, p.z) + 1.6f);

					for (int q = 0; q < track.GetRoadCount(); ++q)
					{
						for (std::size_t k = 0; k < track.GetPath(q).Samples.size(); k += 3)
						{
							const TrackSample& s = track.GetPath(q).Samples[k];

							if (glm::length(glm::vec2(p.x - s.Position.x, p.z - s.Position.z)) < s.HalfWidth + 10.0f)
							{
								level = std::max(level, s.Position.y + 9.6f);
							}
						}
					}
				}

				for (glm::vec3& p : line)
				{
					p.y = level;
				}

				float pier = 0.0f;

				for (std::size_t k = 0; k + 1 < line.size(); ++k)
				{
					const glm::vec3 a = line[k];
					const glm::vec3 b = line[k + 1];
					const glm::vec3 along = glm::normalize(b - a);
					const glm::vec3 across = glm::normalize(glm::cross(along, Up));
					const glm::mat3 r = Basis(across, Up);
					const glm::vec3 mid = (a + b) * 0.5f;
					const float half = glm::length(b - a) * 0.5f + 0.05f;
					FlatMesh& m = S.Flat(mid);
					m.Box(mid - Up * 0.55f, { 2.7f, 0.5f, half }, r, EnvConcrete);
					m.Box(mid - Up * 1.56f, { 1.3f, 0.5f, half }, r, EnvConcreteDark);

					for (const float x : { -1.0f, 1.0f })
					{
						m.Box(mid + across * x * 2.6f + Up * 0.25f, { 0.12f, 0.4f, half }, r, EnvConcrete);
						m.Box(mid + across * x * 0.75f + Up * 0.05f, { 0.06f, 0.1f, half }, r, EnvRust);
					}

					pier += half * 2.0f;

					if (pier > 22.0f)
					{
						const float ground = S.Ground(a.x, a.z) - 1.0f;

						if (S.Clear(a, 2.0f) || (S.WaterLevel && S.WaterLevel(a.x, a.z) > -1e8f))
						{
							pier = 0.0f;
							const float tall = std::max((level - 1.8f - ground) * 0.5f, 0.3f);
							m.Cylinder({ a.x, ground + tall, a.z }, Up, 0.95f, tall, 14, EnvConcrete, EnvConcrete);
							m.Box({ a.x, level - 2.1f, a.z }, { 2.3f, 0.4f, 0.9f }, r, EnvConcrete);
						}
					}
				}

				const bool freight = mark.Size > 1.5f;
				SceneryMover car;
				car.Name = "Train";
				car.Path = line;
				car.Speed = mark.Speed;
				car.Count = freight ? 12 : 6;
				car.Gap = freight ? 15.5f : 19.5f;

				SceneryMover engine;

				// The one under a stunt comes by when the player does: the engine is just past the gap
				// as they take off, and its cars roll on under them.
				if (under < 1e8f)
				{
					const auto& stunts = track.GetStunts();
					int which = 0;
					float whole = 0.0f;
					float to = 0.0f;
					float nearest = 1e9f;

					for (std::size_t k = 0; k < line.size(); ++k)
					{
						whole += k > 0 ? glm::length(line[k] - line[k - 1]) : 0.0f;

						for (std::size_t s = 0; s < stunts.size(); ++s)
						{
							const float d = glm::length(glm::vec2(line[k].x - stunts[s].Centre.x, line[k].z - stunts[s].Centre.z));

							if (d < nearest)
							{
								nearest = d;
								which = static_cast<int>(s);
								to = whole;
							}
						}
					}

					const float speed = std::max(mark.Speed, 1.0f);
					const int points = static_cast<int>(whole / 6.0f);
					std::vector<glm::vec3> even;
					float along = 0.0f;
					std::size_t k = 1;

					for (int i = 0; i <= points; ++i)
					{
						const float want = whole * static_cast<float>(i) / static_cast<float>(points);

						while (k + 1 < line.size() && along + glm::length(line[k] - line[k - 1]) < want)
						{
							along += glm::length(line[k] - line[k - 1]);
							++k;
						}

						even.push_back(glm::mix(line[k - 1], line[k], std::clamp((want - along) / std::max(glm::length(line[k] - line[k - 1]), 1e-3f), 0.0f, 1.0f)));
					}

					car.Path = std::move(even);
					car.Cue = which;
					car.Step = whole / static_cast<float>(points) / speed;
					car.Begin = -0.35f - to / speed;
					car.Gap /= speed;
					car.Count = 22;
					engine = car;
					engine.Name = "Locomotive";
					engine.Count = 1;
					car.Begin += 17.5f / speed; // Behind the engine, all of them.
					engine.Mesh = LocomotiveMesh();
				}
				const glm::mat3 one(1.0f);

				if (freight)
				{
					car.Mesh = TankCarMesh();
				}
				else
				{
					car.Mesh.Box({ 0, 2.2f, 0 }, { 1.45f, 1.6f, 9.3f }, one, EnvMetal);
					car.Mesh.Box({ 0, 2.6f, 0 }, { 1.49f, 0.55f, 8.8f }, one, EnvWindowWarm);
					car.Mesh.Box({ 0, 1.5f, 0 }, { 1.48f, 0.16f, 9.3f }, one, EnvNeonCyan);
					car.Mesh.Box({ 0, 3.9f, 0 }, { 1.1f, 0.2f, 8.4f }, one, EnvMetalDark);
				}

				for (const float z : { -5.2f, 5.2f })
				{
					if (!freight)
					{
						car.Mesh.Box({ 0, 0.55f, z }, { 1.1f, 0.4f, 1.5f }, one, EnvBlackPaint);
					}
				}

				S.Move(std::move(car));

				if (engine.Cue >= 0)
				{
					S.Move(std::move(engine));
				}
			}

			static SceneryMover Shark()
			{
				SceneryMover fish;
				fish.Name = "Shark";
				fish.Mesh = SharkMesh();
				return fish;
			}

			// A pool of sharks round `at`: they circle with their fins out.
			void Sharks(const CourseLandmark& mark) const
			{
				const float water = S.WaterLevel ? S.WaterLevel(mark.At.x, mark.At.y) : -1e9f;

				if (water < -1e8f)
				{
					S.Fault("the sharks have no water under them");
					return;
				}

				const glm::vec3 centre(mark.At.x, water, mark.At.y);

				for (int k = 0; k < 3; ++k)
				{
					SceneryMover fish = Shark();
					const float r = (9.0f + 5.0f * static_cast<float>(k)) * mark.Size;

					for (int i = 0; i < 12; ++i)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(k == 1 ? -i : i) / 12.0f;
						fish.Path.push_back(centre + glm::vec3(std::cos(a) * r * 0.8f, -0.75f, std::sin(a) * r));
					}

					fish.Closed = true;
					fish.Speed = 5.0f + 1.5f * static_cast<float>(k);
					fish.Count = 2;
					fish.Gap = r * 2.6f;
					S.Move(std::move(fish));
				}

			}

			// A burning hoop over the road, to be jumped through.
			void FireRing(const CourseLandmark& mark, const Track& track) const
			{
				const TrackLocation on = track.LocateNear(0, { mark.At.x, S.Ground(mark.At.x, mark.At.y) + 5.0f, mark.At.y });

				if (!on.Valid)
				{
					// Another route may pass its jump by.
					if (track.GetDesign().RouteName == CourseDesign().RouteName)
					{
						S.Fault("the fire ring is not on the road");
					}

					return;
				}

				const TrackFrame road = track.Sample(0, on.Along);
				const glm::vec3 right = glm::normalize(glm::vec3(road.Right.x, 0, road.Right.z));
				const float radius = road.HalfWidth + 1.4f;
				const glm::vec3 centre = road.Position + Up * 4.6f;
				FlatMesh& m = S.Flat(centre);

				for (int k = 0; k < 40; ++k)
				{
					const auto at = [&](int i) { const float a = glm::two_pi<float>() * static_cast<float>(i) / 40.0f; return centre + (right * std::cos(a) + Up * std::sin(a)) * radius; };
					Beam(m, at(k), at(k + 1), 0.32f, EnvRustDark, 8);
				}

				for (const float side : { -1.0f, 1.0f })
				{
					const glm::vec3 foot = centre + right * side * (radius + 0.3f);
					Beam(m, { foot.x, S.Ground(foot.x, foot.z) - 1.0f, foot.z }, foot, 0.4f, EnvRustDark, 10);
				}

				// Tongues of fire round it, on two hoops that turn against each other.
				for (const float way : { -1.0f, 1.0f })
				{
					SceneryMover fire;
					fire.Name = "Fire ring";
					fire.At = centre;
					fire.Yaw = std::atan2(-road.Forward.x, -road.Forward.z);
					fire.Axis = { 0, 0, 1 };
					fire.Spin = way * 1.7f;

					for (int k = 0; k < 44; ++k)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(k) / 44.0f;
						const glm::vec3 out(std::cos(a), std::sin(a), 0.0f);
						const glm::vec3 round(-out.y * way, out.x * way, 0.0f);
						const float tall = 0.9f + 0.7f * std::abs(std::sin(static_cast<float>(k) * 2.3f));
						fire.Mesh.Cone(out * (radius + (k % 2 ? 0.1f : -0.15f)), glm::normalize(out * (k % 3 ? 0.8f : -0.5f) - round), 0.42f, 0.02f, tall * 1.5f, 7, k % 4 ? EnvFlame : EnvSodium);
					}

					S.Move(std::move(fire));
				}

				S.Light(centre, { 1.0f, 0.5f, 0.15f }, 2600.0f, 40.0f);
			}

			void CableCar(const CourseLandmark& mark) const
			{
				// Straight between its pylons, each point that high above the ground.
				std::vector<glm::vec3> line = mark.Path;

				if (line.size() < 2)
				{
					return;
				}

				for (glm::vec3& p : line)
				{
					const glm::vec3 foot(p.x, S.Ground(p.x, p.z), p.z);
					const float tall = std::clamp(p.y * 0.2f, 14.0f, 30.0f);
					p.y = foot.y + tall;
					Lattice(S.Flat(foot), foot - Up * 1.0f, glm::mat3(1.0f), tall + 1.0f, 2.6f, 0.7f, 0.16f, EnvMetal, 5);
					S.Flat(foot).Box(p, { 3.4f, 0.25f, 3.4f }, glm::mat3(1.0f), EnvMetalDark);
				}

				for (std::size_t k = 0; k + 1 < line.size(); ++k)
				{
					// In pieces, for the chunks.
					for (int i = 0; i < 12; ++i)
					{
						const auto at = [&](int n) { return glm::mix(line[k], line[k + 1], static_cast<float>(n) / 12.0f); };
						Beam(S.Flat(at(i)), at(i), at(i + 1), 0.06f, EnvBlackPaint, 4);
					}
				}

				SceneryMover car;
				car.Name = "Cable car";
				car.Path = line;
				car.Speed = mark.Speed;
				car.Count = 5;
				car.Gap = 150.0f;
				car.Upright = true;
				const glm::mat3 one(1.0f);
				car.Mesh.Box({ 0, -1.3f, 0 }, { 0.08f, 1.3f, 0.08f }, one, EnvMetalDark);
				car.Mesh.Box({ 0, -4.0f, 0 }, { 1.4f, 1.3f, 2.0f }, one, EnvRedPaint);
				car.Mesh.Box({ 0, -3.7f, 0 }, { 1.44f, 0.6f, 2.04f }, one, EnvGlassDark);
				S.Move(std::move(car));
			}
		};

	} // namespace

	std::vector<glm::vec3> SmoothPath(const std::vector<glm::vec3>& points, bool closed, float step)
	{
		std::vector<glm::vec3> out;
		const int n = static_cast<int>(points.size());

		if (n < 3)
		{
			return points;
		}

		const auto at = [&](int i) { return points[static_cast<std::size_t>(closed ? (i % n + n) % n : std::clamp(i, 0, n - 1))]; };

		for (int i = 0; i < (closed ? n : n - 1); ++i)
		{
			const int steps = std::max(2, static_cast<int>(glm::length(at(i + 1) - at(i)) / step));

			for (int k = 0; k < steps; ++k)
			{
				const float t = static_cast<float>(k) / static_cast<float>(steps);
				const glm::vec3 a = at(i - 1);
				const glm::vec3 b = at(i);
				const glm::vec3 c = at(i + 1);
				const glm::vec3 d = at(i + 2);
				out.push_back(0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t * t + (3.0f * b - a - 3.0f * c + d) * t * t * t));
			}
		}

		if (!closed)
		{
			out.push_back(points.back());
		}

		return out;
	}

	int BuildLandmarks(const Track& track, PropSink& sink)
	{
		using Make = void (*)(const Builder&, const CourseLandmark&, const Track&);
		static const std::map<std::string, Make> makers{
			{ "ferris", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Ferris(m); } },
			{ "tower", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Tower(m); } },
			{ "obelisk", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Obelisk(m); } },
			{ "watertower", [](const Builder& b, const CourseLandmark& m, const Track&) { b.WaterTower(m); } },
			{ "lighthouse", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Lighthouse(m); } },
			{ "ship", [](const Builder& b, const CourseLandmark& m, const Track&) { b.AtSea(m, false); } },
			{ "yacht", [](const Builder& b, const CourseLandmark& m, const Track&) { b.AtSea(m, true); } },
			{ "gantrycrane", [](const Builder& b, const CourseLandmark& m, const Track&) { b.GantryCrane(m); } },
			{ "turbine", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Turbine(m); } },
			{ "windmill", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Windmill(m); } },
			{ "church", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Church(m); } },
			{ "castle", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Castle(m); } },
			{ "gasstation", [](const Builder& b, const CourseLandmark& m, const Track&) { b.GasStation(m); } },
			{ "pagoda", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Pagoda(m); } },
			{ "dragon", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Dragon(m); } },
			{ "refinery", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Refinery(m); } },
			{ "arch", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Arch(m); } },
			{ "sawmill", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Sawmill(m); } },
			{ "firetower", [](const Builder& b, const CourseLandmark& m, const Track&) { b.FireTower(m); } },
			{ "stadium", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Stadium(m); } },
			{ "blimp", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Blimp(m); } },
			{ "balloon", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Balloon(m); } },
			{ "helicopter", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Helicopter(m); } },
			{ "plane", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Plane(m); } },
			{ "train", [](const Builder& b, const CourseLandmark& m, const Track& t) { b.Train(m, t); } },
			{ "sharks", [](const Builder& b, const CourseLandmark& m, const Track&) { b.Sharks(m); } },
			{ "firering", [](const Builder& b, const CourseLandmark& m, const Track& t) { b.FireRing(m, t); } },
			{ "cablecar", [](const Builder& b, const CourseLandmark& m, const Track&) { b.CableCar(m); } },
		};
		const Builder builder{ sink };
		const std::vector<std::string> models = GetLandmarkModels(track.GetDesign());
		int made = 0;
		int index = -1;

		for (const CourseLandmark& mark : track.GetDesign().Landmarks)
		{
			++index;
			const auto maker = makers.find(mark.Kind);

			if (maker == makers.end())
			{
				sink.Fault("there is no landmark called \"" + mark.Kind + "\"");
				continue;
			}

			const std::string& model = models[static_cast<std::size_t>(index)];

			if (sink.Into && !model.empty())
			{
				// What runs along a path stays where the path is.
				const bool still = mark.Path.empty();
				sink.Into(model, still ? glm::vec3(mark.At.x, sink.Ground(mark.At.x, mark.At.y), mark.At.y) : glm::vec3(0.0f), still ? glm::radians(mark.Yaw) : 0.0f, index);
			}

			maker->second(builder, mark, track);
			++made;

			if (sink.Into)
			{
				sink.Into({}, {}, 0.0f, -1);
			}
		}

		return made;
	}

	std::vector<std::string> GetLandmarkModels(const CourseDesign& design)
	{
		static const std::map<std::string, const char*> names{
			{ "ferris", "Ferris Wheel" },
			{ "tower", "Tower" },
			{ "obelisk", "Obelisk" },
			{ "watertower", "Water Tower" },
			{ "lighthouse", "Lighthouse" },
			{ "gantrycrane", "Gantry Crane" },
			{ "turbine", "Wind Turbine" },
			{ "windmill", "Windmill" },
			{ "church", "Church" },
			{ "castle", "Castle" },
			{ "gasstation", "Gas Station" },
			{ "pagoda", "Pagoda" },
			{ "dragon", "Dragon" },
			{ "refinery", "Refinery" },
			{ "arch", "Rock Arch" },
			{ "sawmill", "Sawmill" },
			{ "firetower", "Fire Tower" },
			{ "stadium", "Stadium" },
			{ "train", "Railway" },
			{ "firering", "Fire Ring" },
			{ "cablecar", "Cable Car" },
		};
		std::map<std::string, int> count;
		std::vector<std::string> out;

		for (const CourseLandmark& mark : design.Landmarks)
		{
			const auto name = names.find(mark.Kind);
			const int number = name == names.end() ? 0 : ++count[mark.Kind];
			out.push_back(number == 0 ? "" : std::string("Landmarks/") + name->second + (number > 1 ? " " + std::to_string(number) : ""));
		}

		return out;
	}

} // namespace TakedownRush
