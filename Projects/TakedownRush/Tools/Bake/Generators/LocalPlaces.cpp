#include "Tools/Bake/Generators/LocalPlaces.h"

#include "Tools/Bake/Generators/SceneryLife.h"
#include "Tools/Bake/Generators/SceneryTextures.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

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

		// One place's own coordinates: x along the road, y up, -z toward the road.
		struct Plot
		{
			PropSink& Sink;
			glm::vec3 P;
			float Yaw;
			glm::mat3 R;
			FlatMesh& M;

			Plot(PropSink& sink, const glm::vec3& p, float yaw)
				: Sink(sink)
				, P(p)
				, Yaw(yaw)
				, R(RotY(yaw))
				, M(sink.Flat(p))
			{
			}

			glm::vec3 At(float x, float y, float z) const { return P + R * glm::vec3(x, y, z); }
			void Box(const glm::vec3& c, const glm::vec3& half, int swatch, float turn = 0.0f) { M.Box(P + R * c, half, R * RotY(turn), swatch); }

			void Beam(const glm::vec3& a, const glm::vec3& b, float radius, int swatch, int sides = 6)
			{
				const glm::vec3 d = b - a;
				M.Cylinder(P + R * ((a + b) * 0.5f), R * glm::normalize(d), radius, glm::length(d) * 0.5f, sides, swatch, swatch, true);
			}

			void Post(float x, float z, float y0, float y1, float radius, int swatch) { Beam({ x, y0, z }, { x, y1, z }, radius, swatch, 8); }

			// The level ground it stands on.
			// Where the land falls away from it a bank of the same land runs down.
			void Pad(float hw, float hd, int swatch)
			{
				const auto ring = [&](float grow, float y)
				{
					std::vector<glm::vec3> points;
					constexpr int Corner = 5;
					const float round = 1.6f + grow;

					for (int k = 0; k < 4 * (Corner + 1); ++k)
					{
						const int quarter = k / (Corner + 1);
						const float a = glm::half_pi<float>() * (static_cast<float>(quarter) + static_cast<float>(k % (Corner + 1)) / Corner);
						const float sx = quarter == 0 || quarter == 3 ? 1.0f : -1.0f;
						const float sz = quarter < 2 ? 1.0f : -1.0f;
						points.push_back(At(sx * (hw - 1.6f) + std::cos(a) * round, y, sz * (hd - 1.6f) + std::sin(a) * round));
					}

					return points;
				};
				M.Loft({ ring(0.05f, 0.02f), ring(0.0f, 0.05f) }, swatch, false, true);
				M.Loft({ ring(5.0f, -3.4f), ring(0.0f, 0.03f) }, EnvGround, false, false);
			}

			// Two slopes, the ridge along x, with the gable ends closed.
			void Gable(const glm::vec3& c, float hw, float hd, float rise, int roof, int wall)
			{
				const glm::vec3 a = At(c.x - hw, c.y, c.z - hd);
				const glm::vec3 b = At(c.x + hw, c.y, c.z - hd);
				const glm::vec3 d = At(c.x + hw, c.y, c.z + hd);
				const glm::vec3 e = At(c.x - hw, c.y, c.z + hd);
				const glm::vec3 r0 = At(c.x - hw, c.y + rise, c.z);
				const glm::vec3 r1 = At(c.x + hw, c.y + rise, c.z);
				const glm::vec3 front = R * glm::vec3(0, hd, -rise);
				const glm::vec3 back = R * glm::vec3(0, hd, rise);
				const glm::vec3 left = R * glm::vec3(-1, 0, 0);
				const glm::vec3 right = R * glm::vec3(1, 0, 0);
				M.Quad(a, b, r1, r0, roof, &front);
				M.Quad(d, e, r0, r1, roof, &back);
				M.Tri(a, r0, e, wall, &left);
				M.Tri(b, d, r1, wall, &right);
				const glm::vec3 down = -Up; // Under the eaves.
				M.Quad(a, b, d, e, wall, &down);
			}

			void Sign(const std::string& text, const glm::vec3& c, float width, float height, int swatch) { LampText(M, text, P + R * c, R * glm::vec3(-1, 0, 0), Up, width, height, swatch); }

			// A strip of people, cheering toward the road.
			void People(float x, float y, float z, std::uint32_t pick)
			{
				const SignRect cell = CrowdCell(static_cast<int>(pick % static_cast<std::uint32_t>(CrowdStrips)));
				const glm::vec3 a = At(x + 2.2f, y, z);
				const glm::vec3 b = At(x - 2.2f, y, z);
				Sink.Crowd(P).Quad(a, b, b + Up * CrowdHeight, a + Up * CrowdHeight, { cell.Min.x, cell.Max.y }, cell.Max, { cell.Max.x, cell.Min.y }, cell.Min, R * glm::vec3(0, 0, -1));
			}

			void Parasol(float x, float y, float z, int swatch)
			{
				Post(x, z, y, y + 2.4f, 0.04f, EnvWhitePaint);
				M.Cone(At(x, y + 2.15f, z), Up, 1.5f, 0.06f, 0.55f, 12, swatch);
			}

			SceneryMover Mover(const char* name, const glm::vec3& c) const
			{
				SceneryMover what;
				what.Name = name;
				what.At = P + R * c;
				what.Yaw = Yaw;
				return what;
			}
		};

		void Bar(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, float radius, int swatch, int sides = 6)
		{
			const glm::vec3 d = b - a;
			m.Cylinder((a + b) * 0.5f, glm::normalize(d), radius, glm::length(d) * 0.5f, sides, swatch, swatch, true);
		}

		// --- The forest ---

		void Sawmill(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(14.0f, 8.0f, EnvConcreteDark);

			// An open hall on posts, the blade turning in a log at the front of it.
			for (const float x : { -7.6f, -2.6f, 2.6f, 7.6f })
			{
				o.Post(x, -4.4f, 0.0f, 5.2f, 0.17f, EnvWoodDark);
				o.Post(x, 4.4f, 0.0f, 5.2f, 0.17f, EnvWoodDark);
			}

			o.Box({ 0, 5.1f, -4.4f }, { 8.2f, 0.18f, 0.18f }, EnvWoodDark);
			o.Box({ 0, 5.1f, 4.4f }, { 8.2f, 0.18f, 0.18f }, EnvWoodDark);
			o.Box({ 0, 2.4f, 4.6f }, { 8.0f, 2.4f, 0.12f }, EnvWood);
			o.Gable({ 0, 5.3f, 0 }, 9.0f, 5.8f, 2.7f, EnvRust, EnvWood);
			o.Box({ 0, 0.55f, -1.6f }, { 7.0f, 0.12f, 0.75f }, EnvMetalDark);

			for (int k = -3; k <= 3; ++k)
			{
				o.Beam({ static_cast<float>(k) * 2.1f, 0.17f, -1.0f }, { static_cast<float>(k) * 2.1f, 0.17f, -2.2f }, 0.3f, EnvMetalDark, 8);
			}

			o.Beam({ -6.4f, 1.2f, -1.6f }, { 0.2f, 1.2f, -1.6f }, 0.52f, EnvTrunk, 12);
			o.Box({ 3.8f, 0.92f, -1.95f }, { 3.2f, 0.24f, 0.2f }, EnvWood);
			o.Box({ 3.8f, 0.92f, -1.3f }, { 3.2f, 0.24f, 0.2f }, EnvWood);
			{
				SceneryMover blade = o.Mover("Saw blade", { 0.4f, 1.1f, -1.62f });
				blade.Axis = o.R * glm::vec3(0, 0, 1);
				blade.Spin = 14.0f;
				blade.Mesh.Cylinder(glm::vec3(0.0f), { 0, 0, 1 }, 1.2f, 0.025f, 28, EnvMetal, EnvMetal);
				blade.Mesh.Cylinder(glm::vec3(0.0f), { 0, 0, 1 }, 0.3f, 0.06f, 12, EnvRedPaint, EnvRedPaint);

				for (int k = 0; k < 14; ++k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / 14.0f;
					blade.Mesh.Box({ std::cos(a) * 1.2f, std::sin(a) * 1.2f, 0 }, { 0.09f, 0.09f, 0.03f }, glm::mat3(1.0f), EnvMetalDark);
				}

				sink.Move(std::move(blade));
			}

			// A belt carries the dust up to the heap; planks wait in stacks on the other side.
			o.Beam({ 7.0f, 1.2f, 0.4f }, { 11.4f, 5.6f, 0.4f }, 0.35f, EnvCraneYellow, 4);
			o.M.Cone(o.At(11.8f, 0.0f, 0.4f), Up, 2.1f, 0.15f, 3.6f, 18, EnvSand);
			o.Post(8.4f, 0.4f, 0.0f, 2.6f, 0.12f, EnvMetalDark);
			o.Post(10.4f, 0.4f, 0.0f, 4.6f, 0.12f, EnvMetalDark);

			for (int k = 0; k < 3; ++k)
			{
				const int high = 2 + static_cast<int>((pick >> k) % 3u);

				for (int row = 0; row < high; ++row)
				{
					o.Box({ -11.4f, 0.3f + 0.5f * static_cast<float>(row), -4.6f + 3.2f * static_cast<float>(k) }, { row % 2 ? 1.82f : 1.9f, 0.25f, row % 2 ? 1.14f : 1.2f }, row % 2 ? EnvWood : EnvRoofTerracotta);
				}
			}

			o.Box({ 0, 6.35f, -5.0f }, { 4.4f, 0.85f, 0.1f }, EnvWoodDark);
			o.Sign("SAWMILL", { 0, 6.35f, -5.16f }, 8.0f, 1.15f, EnvSignLight);
		}

		void Camp(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			constexpr int cloth[] = { EnvRedPaint, EnvSignBlue, EnvCraneYellow, EnvContainer2 };
			o.Pad(11.0f, 7.0f, EnvEarth);

			for (int k = 0; k < 3; ++k)
			{
				const float x = -7.0f + 6.2f * static_cast<float>(k);
				const float z = k == 1 ? 3.6f : 1.4f;
				o.Gable({ x, 0.05f, z }, 1.9f, 1.5f, 1.9f, cloth[(pick + static_cast<std::uint32_t>(k)) % 4u], EnvBlackPaint);
			}

			// The fire, a ring of stones and logs to sit on.
			for (int k = 0; k < 9; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / 9.0f;
				o.Box({ -0.6f + std::cos(a) * 0.95f, 0.15f, -2.8f + std::sin(a) * 0.95f }, { 0.22f, 0.16f, 0.18f }, EnvRockDark, a);
			}

			o.M.Cone(o.At(-0.6f, 0.05f, -2.8f), Up, 0.55f, 0.02f, 1.5f, 7, EnvFlame);
			o.Beam({ -3.4f, 0.32f, -4.0f }, { -3.0f, 0.32f, -1.4f }, 0.27f, EnvTrunk, 8);
			o.Beam({ 1.9f, 0.32f, -4.0f }, { 1.6f, 0.32f, -1.4f }, 0.27f, EnvTrunk, 8);
			o.People(-0.4f, 0.1f, 0.2f, pick);
			sink.Light(o.At(-0.6f, 1.6f, -2.8f), { 1.0f, 0.5f, 0.18f }, 320.0f, 15.0f);
			// A canoe on trestles and a camper van.
			o.Beam({ 5.6f, 0.9f, -4.4f }, { 9.8f, 0.9f, -4.4f }, 0.42f, EnvContainer1, 8);
			o.Box({ 6.4f, 0.4f, -4.4f }, { 0.08f, 0.45f, 0.5f }, EnvWood);
			o.Box({ 9.0f, 0.4f, -4.4f }, { 0.08f, 0.45f, 0.5f }, EnvWood);
			o.Box({ 8.0f, 1.55f, 5.2f }, { 2.9f, 1.05f, 1.15f }, EnvWhitePaint);
			o.Box({ 8.0f, 1.35f, 4.03f }, { 2.92f, 0.16f, 0.04f }, EnvAccent);
			o.Box({ 7.6f, 2.0f, 4.03f }, { 1.6f, 0.3f, 0.04f }, EnvWindowWarm);

			for (const float x : { 6.2f, 9.8f })
			{
				o.Beam({ x, 0.42f, 4.0f }, { x, 0.42f, 6.4f }, 0.42f, EnvTire, 14);
			}
		}

		void Lookout(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			constexpr float High = 17.0f;

			for (const float x : { -1.0f, 1.0f })
			{
				for (const float z : { -1.0f, 1.0f })
				{
					o.Beam({ x * 3.4f, -3.0f, z * 3.4f }, { x * 2.0f, High, z * 2.0f }, 0.22f, EnvWoodDark);
				}
			}

			for (int k = 0; k < 4; ++k)
			{
				const float y0 = High * static_cast<float>(k) / 4.0f;
				const float y1 = y0 + High / 4.0f;
				const float w0 = 3.2f - 1.2f * y0 / High;
				const float w1 = 3.2f - 1.2f * y1 / High;

				for (const float z : { -1.0f, 1.0f })
				{
					o.Beam({ -w0, y0, z * w0 }, { w1, y1, z * w1 }, 0.1f, EnvWood);
					o.Beam({ w0, y0, z * w0 }, { -w1, y1, z * w1 }, 0.1f, EnvWood);
					o.Beam({ z * w0, y0, -w0 }, { z * w1, y1, w1 }, 0.1f, EnvWood);
				}

				o.Box({ 0, y1 - 0.1f, 0 }, { w1, 0.07f, w1 }, EnvWoodDark);
			}

			o.Box({ 0, High + 0.1f, 0 }, { 3.3f, 0.14f, 3.3f }, EnvWood);
			o.Box({ 0, High + 0.75f, 0 }, { 2.3f, 0.55f, 2.3f }, EnvWood);
			o.Box({ 0, High + 1.9f, 0 }, { 2.2f, 0.65f, 2.2f }, EnvWindowWarm);
			HipRoof(o.M, o.At(0, High + 2.5f, 0), o.R, 3.0f, 1.9f, EnvRoofGreen);

			for (const float x : { -3.2f, 0.0f, 3.2f })
			{
				o.Post(x, -3.2f, High + 0.1f, High + 1.2f, 0.05f, EnvWood);
			}

			o.Box({ 0, High + 1.2f, -3.2f }, { 3.3f, 0.06f, 0.06f }, EnvWood);
			(void)pick;
		}

		void LumberYard(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(13.0f, 8.0f, EnvEarth);

			// Long trunks between stakes, and the grab that loads them, swinging.
			for (int pile = 0; pile < 2; ++pile)
			{
				const float x0 = pile ? 3.0f : -12.0f;

				for (int row = 0; row < 4; ++row)
				{
					for (int k = 0; k < 6 - row; ++k)
					{
						const float z = 1.0f + 0.98f * (static_cast<float>(k) + 0.5f * static_cast<float>(row));
						const float slip = 0.25f * static_cast<float>((pick >> (row + k)) & 3u);
						o.Beam({ x0 + slip, 0.5f + 0.84f * static_cast<float>(row), z }, { x0 + 8.4f + slip, 0.5f + 0.84f * static_cast<float>(row), z }, 0.48f, EnvTrunk, 9);
					}
				}

				for (const float x : { 1.5f, 7.0f })
				{
					o.Post(x0 + x, 0.35f, 0.0f, 3.9f, 0.12f, EnvMetalDark);
					o.Post(x0 + x, 6.6f, 0.0f, 3.9f, 0.12f, EnvMetalDark);
				}
			}

			const glm::vec3 foot(-1.0f, 0.0f, -3.4f);
			o.Box(foot + glm::vec3(-1.3f, 0.5f, 0), { 0.42f, 0.5f, 2.3f }, EnvTire);
			o.Box(foot + glm::vec3(1.3f, 0.5f, 0), { 0.42f, 0.5f, 2.3f }, EnvTire);
			SceneryMover grab = o.Mover("Log grab", foot + glm::vec3(0, 1.05f, 0));
			grab.Spin = 0.33f;
			FlatMesh& g = grab.Mesh;
			const glm::mat3 one(1.0f);
			g.Box({ 0, 0.9f, 0.5f }, { 1.3f, 0.9f, 1.6f }, one, EnvSignGreen);
			g.Box({ -0.7f, 1.4f, -1.2f }, { 0.55f, 0.95f, 0.6f }, one, EnvGlassDark);
			Bar(g, { 0.4f, 1.4f, -0.6f }, { 0.4f, 5.0f, -2.8f }, 0.19f, EnvCraneYellow);
			Bar(g, { 0.4f, 5.0f, -2.8f }, { 0.4f, 4.4f, -5.8f }, 0.16f, EnvCraneYellow);
			Bar(g, { 0.4f, 4.4f, -5.8f }, { 0.4f, 3.5f, -5.8f }, 0.07f, EnvMetalDark);
			Bar(g, { -2.6f, 3.3f, -5.8f }, { 3.4f, 3.3f, -5.8f }, 0.4f, EnvTrunk, 10);
			sink.Move(std::move(grab));
		}

		// --- The coast ---

		void Lounger(Plot& o, float x, float y, float z, int swatch)
		{
			o.Box({ x, y + 0.3f, z - 0.3f }, { 0.36f, 0.06f, 0.8f }, swatch);
			o.Box({ x, y + 0.55f, z + 0.62f }, { 0.36f, 0.3f, 0.06f }, swatch);
			o.Box({ x, y + 0.13f, z }, { 0.3f, 0.13f, 0.6f }, EnvWhitePaint);
		}

		void PoolTerrace(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			constexpr float High = 1.3f;
			o.Pad(13.0f, 8.0f, EnvStucco);
			// The deck stands in four strips round the water.
			o.Box({ 0, High * 0.5f, -5.5f }, { 13.0f, High * 0.5f, 2.5f }, EnvSand);
			o.Box({ 0, High * 0.5f, 6.0f }, { 13.0f, High * 0.5f, 2.0f }, EnvSand);
			o.Box({ -10.5f, High * 0.5f, 0.5f }, { 2.5f, High * 0.5f, 3.5f }, EnvSand);
			o.Box({ 10.5f, High * 0.5f, 0.5f }, { 2.5f, High * 0.5f, 3.5f }, EnvSand);
			o.Box({ 0, High * 0.5f - 0.15f, 0.5f }, { 8.0f, High * 0.5f, 3.5f }, EnvNeonCyan);

			for (const float x : { -8.1f, 8.1f })
			{
				o.Box({ x, High + 0.03f, 0.5f }, { 0.22f, 0.05f, 3.6f }, EnvWhitePaint);
			}

			for (const float z : { -3.1f, 4.1f })
			{
				o.Box({ 0, High + 0.04f, z }, { 8.2f, 0.05f, 0.22f }, EnvWhitePaint);
			}

			constexpr int cloth[] = { EnvRedPaint, EnvCraneYellow, EnvSignBlue, EnvAccent };

			for (int k = 0; k < 7; ++k)
			{
				const float x = -10.8f + 3.6f * static_cast<float>(k);
				Lounger(o, x, High, -5.2f, EnvWhitePaint);

				if (k % 2 == 0)
				{
					o.Parasol(x + 1.6f, High, -5.4f, cloth[(pick + static_cast<std::uint32_t>(k / 2)) % 4u]);
				}
			}

			// A water slide winding down into the deep end.
			o.Post(10.6f, 3.4f, High, High + 5.4f, 0.16f, EnvWhitePaint);
			o.Post(10.6f, 1.6f, High, High + 5.4f, 0.16f, EnvWhitePaint);
			o.Box({ 10.6f, High + 5.4f, 2.5f }, { 1.0f, 0.1f, 1.2f }, EnvSignBlue);
			glm::vec3 last(9.6f, High + 5.5f, 2.5f);

			for (int k = 1; k <= 14; ++k)
			{
				const float t = static_cast<float>(k) / 14.0f;
				const glm::vec3 next(9.6f - 5.0f * t, High + 5.5f - 5.2f * (t * 0.7f + 0.3f * t * t), 2.5f - 2.4f * std::sin(t * 4.0f));
				o.Beam(last, next, 0.46f, k % 2 ? EnvCraneYellow : EnvAccent, 10);
				last = next;
			}

			o.People(-4.0f, High, 5.6f, pick);
			o.People(1.0f, High, 5.6f, pick / 7u);
			o.Box({ 0, High + 0.5f, -7.95f }, { 13.0f, 0.08f, 0.06f }, EnvGlassDark);

			for (int k = 0; k <= 6; ++k)
			{
				o.Post(-12.9f + 4.3f * static_cast<float>(k), -7.95f, High - 0.05f, High + 0.45f, 0.04f, EnvMetal);
			}
		}

		void SurfShack(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(9.0f, 5.5f, EnvSand);
			o.Box({ 0, 0.15f, 0.6f }, { 6.0f, 0.18f, 3.6f }, EnvWood);
			o.Box({ 0, 1.8f, 2.2f }, { 4.4f, 1.6f, 1.8f }, EnvContainer1);
			o.Box({ 0, 1.0f, 0.2f }, { 3.4f, 0.75f, 0.3f }, EnvWood);
			o.Box({ 0, 1.8f, 0.15f }, { 3.7f, 0.07f, 0.55f }, EnvWhitePaint);
			o.Box({ 0, 2.4f, 0.38f }, { 3.4f, 0.55f, 0.04f }, EnvWindowWarm);
			o.Gable({ 0, 3.4f, 1.2f }, 5.8f, 4.0f, 1.9f, EnvThatch, EnvThatch);

			for (const float x : { -5.2f, 5.2f })
			{
				o.Post(x, -2.2f, 0.1f, 3.5f, 0.11f, EnvWoodDark);
			}

			// Boards leaning in a row, each with a stripe.
			constexpr int paints[] = { EnvRedPaint, EnvCraneYellow, EnvWhitePaint, EnvSignBlue, EnvAccent, EnvContainer2 };

			for (int k = 0; k < 6; ++k)
			{
				const glm::mat3 lean = o.R * glm::mat3(glm::vec3(0, 0, 1), glm::normalize(glm::vec3(0.16f, 1, 0)), glm::normalize(glm::vec3(-1, 0.16f, 0)));
				const glm::vec3 at = o.At(6.3f, 1.15f, -3.2f + 0.95f * static_cast<float>(k));
				const int paint = paints[(pick + static_cast<std::uint32_t>(k)) % 6u];
				o.M.Box(at, { 0.33f, 1.1f, 0.045f }, lean, paint);
				o.M.Cone(at + lean * glm::vec3(0, 1.1f, 0), lean * glm::vec3(0, 1, 0), 0.33f, 0.03f, 0.5f, 6, paint);
				o.M.Box(at, { 0.05f, 1.12f, 0.055f }, lean, EnvBlackPaint);
			}

			// The rail they lean on.
			o.Beam({ 6.56f, 1.9f, -3.8f }, { 6.56f, 1.9f, 2.2f }, 0.05f, EnvWoodDark);
			o.Post(6.56f, -3.8f, 0.0f, 1.95f, 0.06f, EnvWoodDark);
			o.Post(6.56f, 2.2f, 0.0f, 1.95f, 0.06f, EnvWoodDark);
			o.Parasol(-7.0f, 0.05f, -2.6f, EnvAccent);
			o.Parasol(-7.4f, 0.05f, 1.6f, EnvCraneYellow);
			o.People(-2.0f, 0.35f, -1.6f, pick);
			o.Box({ 0, 4.7f, -2.4f }, { 3.2f, 0.75f, 0.09f }, EnvWood);
			o.Post(-3.0f, -2.25f, 0.1f, 5.3f, 0.09f, EnvWoodDark);
			o.Post(3.0f, -2.25f, 0.1f, 5.3f, 0.09f, EnvWoodDark);
			o.Sign("SURF BAR", { 0, 4.7f, -2.56f }, 5.9f, 1.0f, EnvNeonCyan);
		}

		void BigWheel(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			constexpr float Radius = 12.5f;
			constexpr float Hub = 15.0f;
			o.Pad(12.0f, 6.0f, EnvConcrete);

			for (const float z : { -2.2f, 2.2f })
			{
				o.Beam({ -7.0f, 0.0f, z * 1.5f }, { 0.0f, Hub, z }, 0.3f, EnvWhitePaint, 8);
				o.Beam({ 7.0f, 0.0f, z * 1.5f }, { 0.0f, Hub, z }, 0.3f, EnvWhitePaint, 8);
			}

			o.Beam({ 0, Hub, -2.6f }, { 0, Hub, 2.6f }, 0.42f, EnvRedPaint, 12);
			SceneryMover wheel = o.Mover("Big wheel", { 0, Hub, 0 });
			wheel.Axis = o.R * glm::vec3(0, 0, 1);
			wheel.Spin = 0.16f;
			constexpr int Cars = 12;
			constexpr int paints[] = { EnvRedPaint, EnvCraneYellow, EnvSignBlue, EnvAccent };
			const auto on = [](float a, float radius, float z) { return glm::vec3(std::cos(a) * radius, std::sin(a) * radius, z); };

			for (int k = 0; k < Cars; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / Cars;
				const float b = glm::two_pi<float>() * static_cast<float>(k + 1) / Cars;
				const float mid = (a + b) * 0.5f;

				for (const float z : { -1.3f, 1.3f })
				{
					Bar(wheel.Mesh, { 0, 0, z }, on(a, Radius, z), 0.09f, EnvWhitePaint);
					Bar(wheel.Mesh, on(a, Radius, z), on(mid, Radius * 1.03f, z), 0.13f, EnvWhitePaint);
					Bar(wheel.Mesh, on(mid, Radius * 1.03f, z), on(b, Radius, z), 0.13f, EnvWhitePaint);
					wheel.Mesh.Box(on(mid, Radius * 1.04f, z), glm::vec3(0.17f), glm::mat3(1.0f), k % 2 ? EnvNeonPink : EnvNeonCyan);
				}

				Bar(wheel.Mesh, on(a, Radius, -1.3f), on(a, Radius, 1.3f), 0.07f, EnvMetalDark);
				// Round gondolas look right whichever way up they are.
				const int paint = paints[(pick + static_cast<std::uint32_t>(k)) % 4u];
				wheel.Mesh.Cylinder(on(a, Radius, 0), { 0, 0, 1 }, 1.05f, 0.9f, 14, paint, EnvGlassDark);
			}

			sink.Move(std::move(wheel));
			o.Box({ 8.6f, 1.5f, -3.4f }, { 1.4f, 1.5f, 1.2f }, EnvRedPaint);
			o.Box({ 8.6f, 1.9f, -4.62f }, { 0.9f, 0.5f, 0.04f }, EnvWindowWarm);
			o.M.Cone(o.At(8.6f, 3.0f, -3.4f), Up, 2.3f, 0.08f, 1.3f, 8, EnvCraneYellow);
			o.People(-5.6f, 0.1f, -4.6f, pick);
			o.People(-0.8f, 0.1f, -4.9f, pick / 5u);
			sink.Light(o.At(0, 5.0f, -5.0f), { 1.0f, 0.6f, 0.7f }, 420.0f, 22.0f);
		}

		void BeachCourt(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(12.0f, 6.5f, EnvSand);
			o.Post(0.0f, -4.6f, 0.0f, 2.7f, 0.08f, EnvRedPaint);
			o.Post(0.0f, 4.6f, 0.0f, 2.7f, 0.08f, EnvRedPaint);

			for (int k = 0; k <= 4; ++k)
			{
				o.Beam({ 0, 1.5f + 0.26f * static_cast<float>(k), -4.6f }, { 0, 1.5f + 0.26f * static_cast<float>(k), 4.6f }, 0.025f, k == 4 ? EnvAccent : EnvWhitePaint, 4);
			}

			for (const float z : { -4.4f, 4.4f })
			{
				o.Box({ 0, 0.07f, z }, { 8.6f, 0.02f, 0.05f }, EnvSignBlue);
			}

			for (const float x : { -8.6f, 8.6f })
			{
				o.Box({ x, 0.07f, 0 }, { 0.05f, 0.02f, 4.4f }, EnvSignBlue);
			}

			// The ball goes back and forth over the net.
			SceneryMover ball = o.Mover("Beach ball", { 0, 0, 0 });
			ball.Mesh.Lathe({ { 0.0f, -0.36f }, { 0.25f, -0.25f }, { 0.36f, 0.0f }, { 0.25f, 0.25f }, { 0.0f, 0.36f } }, 12, EnvCraneYellow);
			ball.Closed = true;
			ball.Speed = 6.5f;
			ball.Fixed = true;

			for (int k = 0; k <= 24; ++k)
			{
				const float t = static_cast<float>(k) / 12.0f;
				const float leg = t <= 1.0f ? t : 2.0f - t;
				const float arc = 4.0f * leg * (1.0f - leg);

				if (k < 24)
				{
					ball.Path.push_back(o.At(-6.0f + 12.0f * leg, 1.6f + 3.6f * arc, t <= 1.0f ? 1.2f : -1.0f));
				}
			}

			sink.Move(std::move(ball));

			// The lifeguard's chair and the crowd under parasols.
			for (const float x : { 9.4f, 10.8f })
			{
				o.Beam({ x, 0, -2.0f }, { x, 2.6f, -1.6f }, 0.08f, EnvWhitePaint);
				o.Beam({ x, 0, -0.2f }, { x, 2.6f, -0.6f }, 0.08f, EnvWhitePaint);
			}

			o.Box({ 10.1f, 2.65f, -1.1f }, { 0.95f, 0.07f, 0.8f }, EnvWhitePaint);
			o.Box({ 10.1f, 3.4f, -0.4f }, { 0.95f, 0.7f, 0.06f }, EnvRedPaint);
			o.Parasol(10.1f, 2.7f, -1.1f, EnvRedPaint);

			for (int k = 0; k < 4; ++k)
			{
				o.People(-6.8f + 4.5f * static_cast<float>(k), 0.05f, 5.8f, pick + static_cast<std::uint32_t>(k) * 3u);
			}
		}

		// --- The desert ---

		void Motel(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(16.0f, 8.5f, EnvConcrete);
			o.Box({ 1.5f, 1.8f, 4.8f }, { 13.5f, 1.8f, 3.0f }, EnvStucco);
			o.Box({ 1.5f, 3.75f, 3.6f }, { 14.1f, 0.18f, 4.8f }, EnvRoofTerracotta);
			o.Box({ 1.5f, 3.75f, -1.25f }, { 14.1f, 0.24f, 0.06f }, EnvNeonPink);

			for (int k = 0; k < 6; ++k)
			{
				const float x = -9.6f + 4.45f * static_cast<float>(k);
				o.Box({ x, 1.15f, 1.76f }, { 0.55f, 1.15f, 0.06f }, k % 2 ? EnvSignBlue : EnvRedPaint);
				o.Box({ x + 1.7f, 1.7f, 1.76f }, { 0.85f, 0.65f, 0.05f }, (pick >> k) & 1u ? EnvWindowWarm : EnvGlassDark);
				o.Box({ x + 1.7f, 0.75f, 1.5f }, { 0.5f, 0.25f, 0.24f }, EnvMetal);
				o.Post(x - 1.1f, -0.9f, 0.0f, 3.7f, 0.08f, EnvWhitePaint);
			}

			// The sign a mile of road can read, arrow and all.
			o.Post(-14.0f, -6.0f, -1.0f, 9.0f, 0.24f, EnvMetalDark);
			o.Post(-11.4f, -6.0f, -1.0f, 5.4f, 0.18f, EnvMetalDark);
			o.Box({ -12.4f, 7.8f, -6.0f }, { 3.4f, 1.15f, 0.22f }, EnvBlackPaint);
			o.Sign("MOTEL", { -12.4f, 7.8f, -6.3f }, 6.0f, 1.7f, EnvNeonPink);
			o.Box({ -12.4f, 5.9f, -6.0f }, { 2.4f, 0.55f, 0.18f }, EnvBlackPaint);
			o.Sign("VACANCY", { -12.4f, 5.9f, -6.24f }, 4.4f, 0.75f, EnvNeonCyan);

			for (int k = 0; k < 7; ++k)
			{
				const float t = static_cast<float>(k) / 6.0f;
				o.Box({ -8.76f - 1.84f * t * t, 9.05f - 3.25f * t, -6.0f }, glm::vec3(0.25f), EnvNeonYellow);
			}

			sink.Light(o.At(-12.4f, 6.4f, -8.0f), { 1.0f, 0.4f, 0.7f }, 300.0f, 16.0f);

			if (sink.Parked)
			{
				sink.Parked(o.At(-4.6f, 0.08f, -4.6f), yaw + glm::pi<float>());
				sink.Parked(o.At(4.4f, 0.08f, -4.6f), yaw);
			}
		}

		void MineHead(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			constexpr float High = 13.0f;
			o.Pad(11.0f, 7.0f, EnvEarth);

			for (const float x : { -1.7f, 1.7f })
			{
				o.Beam({ x * 1.5f, 0, -2.0f }, { x, High, 0 }, 0.22f, EnvWoodDark);
				o.Beam({ x * 1.5f, 0, 2.0f }, { x, High, 0 }, 0.22f, EnvWoodDark);
				o.Beam({ x, 0, 9.0f - 2.5f }, { x, High, 0 }, 0.2f, EnvWoodDark);
			}

			for (const float y : { 3.4f, 6.6f, 9.8f })
			{
				const float z = 2.0f * (1.0f - y / High);
				o.Box({ 0, y, -z }, { 2.4f, 0.13f, 0.13f }, EnvWood);
				o.Box({ 0, y, z }, { 2.4f, 0.13f, 0.13f }, EnvWood);
			}

			for (const float x : { -0.7f, 0.7f })
			{
				SceneryMover wheel = o.Mover("Winding wheel", { x, High + 0.4f, 0 });
				wheel.Axis = o.R * glm::vec3(1, 0, 0);
				wheel.Spin = x > 0.0f ? 1.5f : -1.5f;

				for (int k = 0; k < 16; ++k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / 16.0f;
					const float b = glm::two_pi<float>() * static_cast<float>(k + 1) / 16.0f;
					Bar(wheel.Mesh, { 0, std::cos(a) * 1.9f, std::sin(a) * 1.9f }, { 0, std::cos(b) * 1.9f, std::sin(b) * 1.9f }, 0.11f, EnvRust);

					if (k % 2 == 0)
					{
						Bar(wheel.Mesh, glm::vec3(0.0f), { 0, std::cos(a) * 1.9f, std::sin(a) * 1.9f }, 0.05f, EnvRust, 4);
					}
				}

				sink.Move(std::move(wheel));
			}

			// The winding house, a heap of ore and a tub on rails.
			o.Box({ 6.8f, 1.9f, 2.6f }, { 3.2f, 1.9f, 2.6f }, EnvRust);
			o.Gable({ 6.8f, 3.8f, 2.6f }, 3.6f, 3.1f, 1.5f, EnvRustDark, EnvRust);
			o.Box({ 6.8f, 1.2f, -0.04f }, { 0.9f, 1.2f, 0.06f }, EnvBlackPaint);
			o.M.Cone(o.At(-7.2f, 0.0f, 2.0f), Up, 3.6f, 0.4f, 3.4f, 14, EnvRockDark);
			o.Box({ -2.0f, 0.12f, -5.2f }, { 8.6f, 0.05f, 0.05f }, EnvMetal);
			o.Box({ -2.0f, 0.12f, -4.2f }, { 8.6f, 0.05f, 0.05f }, EnvMetal);

			for (int k = 0; k < 3; ++k)
			{
				const float x = -8.0f + 2.7f * static_cast<float>(k);
				o.Box({ x, 0.95f, -4.7f }, { 1.05f, 0.55f, 0.72f }, EnvMetalDark);
				o.M.Cone(o.At(x, 1.45f, -4.7f), Up, 0.72f, 0.1f, 0.45f, 8, (pick + static_cast<std::uint32_t>(k)) % 3u ? EnvRockDark : EnvChevronYellow);
				o.Beam({ x - 0.6f, 0.36f, -5.35f }, { x - 0.6f, 0.36f, -4.05f }, 0.24f, EnvTire, 10);
				o.Beam({ x + 0.6f, 0.36f, -5.35f }, { x + 0.6f, 0.36f, -4.05f }, 0.24f, EnvTire, 10);
			}
		}

		void WindPumps(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(9.0f, 6.0f, EnvEarth);
			constexpr float High = 9.5f;

			for (const float x : { -1.0f, 1.0f })
			{
				for (const float z : { -1.0f, 1.0f })
				{
					o.Beam({ -3.0f + x * 1.5f, 0, z * 1.5f }, { -3.0f + x * 0.2f, High, z * 0.2f }, 0.09f, EnvMetal);
				}
			}

			for (const float y : { 2.5f, 5.0f, 7.4f })
			{
				const float w = 1.5f - 1.3f * y / High;
				o.Box({ -3.0f, y, -w }, { w, 0.05f, 0.05f }, EnvMetal);
				o.Box({ -3.0f, y, w }, { w, 0.05f, 0.05f }, EnvMetal);
			}

			o.Box({ -3.0f, High + 0.1f, 1.6f }, { 0.05f, 0.7f, 0.9f }, EnvRedPaint);
			o.Beam({ -3.0f, High + 0.1f, -0.9f }, { -3.0f, High + 0.1f, 1.0f }, 0.08f, EnvMetal);
			o.Box({ -3.0f, High, 0 }, { 0.26f, 0.09f, 0.26f }, EnvMetal);
			SceneryMover fan = o.Mover("Wind pump", { -3.0f, High + 0.1f, -0.95f });
			fan.Axis = o.R * glm::vec3(0, 0, 1);
			fan.Spin = 2.1f;

			for (int k = 0; k < 14; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / 14.0f;
				const glm::vec3 out(std::cos(a), std::sin(a), 0);
				const glm::vec3 across(-out.y, out.x, 0);
				const glm::mat3 frame(glm::normalize(across + glm::vec3(0, 0, 0.45f)), out, glm::normalize(glm::cross(glm::normalize(across + glm::vec3(0, 0, 0.45f)), out)));
				fan.Mesh.Box(out * 1.35f, { 0.2f, 0.75f, 0.02f }, frame, k % 7 == 0 ? EnvRedPaint : EnvMetal);
			}

			sink.Move(std::move(fan));
			// The tank it fills, a trailer home and its washing.
			o.M.Cylinder(o.At(0.6f, 0.75f, 2.4f), Up, 1.8f, 0.75f, 18, EnvRust, EnvWater);
			o.Box({ 5.6f, 1.6f, 1.6f }, { 3.2f, 1.1f, 1.3f }, EnvMetal);
			o.Box({ 5.6f, 1.45f, 0.28f }, { 3.22f, 0.18f, 0.04f }, pick % 2u ? EnvContainer1 : EnvRedPaint);
			o.Box({ 4.4f, 1.9f, 0.27f }, { 0.7f, 0.4f, 0.04f }, EnvWindowWarm);
			o.Box({ 6.6f, 1.5f, 0.26f }, { 0.42f, 0.9f, 0.04f }, EnvWhitePaint);
			o.Post(-7.4f, -3.4f, 0, 2.3f, 0.06f, EnvWood);
			o.Post(-0.6f, -3.4f, 0, 2.3f, 0.06f, EnvWood);
			o.Beam({ -7.4f, 2.2f, -3.4f }, { -0.6f, 2.2f, -3.4f }, 0.02f, EnvWhitePaint, 4);
			constexpr int cloth[] = { EnvRedPaint, EnvWhitePaint, EnvSignBlue, EnvCraneYellow, EnvWhitePaint };

			for (int k = 0; k < 5; ++k)
			{
				o.Box({ -6.6f + 1.3f * static_cast<float>(k), 1.65f, -3.4f }, { 0.45f, 0.52f, 0.02f }, cloth[(static_cast<std::uint32_t>(k) + pick) % 5u]);
			}
		}

		// --- The Alps ---

		void SkiLift(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(15.0f, 6.5f, EnvSnow);
			constexpr float High = 7.5f;

			// Chairs go round between two wheels.
			for (const float x : { -12.0f, 0.0f, 12.0f })
			{
				o.Post(x, 1.0f, -1.0f, High + 0.3f, 0.3f, EnvMetal);
				o.Box({ x, High + 0.18f, 1.0f }, { 0.2f, 0.16f, 2.7f }, EnvSignGreen);
			}

			SceneryMover chairs = o.Mover("Ski lift", { 0, 0, 0 });
			chairs.Closed = true;
			chairs.Speed = 2.6f;
			chairs.Upright = true;
			chairs.Count = 9;
			chairs.Gap = 6.2f;
			constexpr int Turn = 7;

			for (int k = 0; k <= Turn; ++k)
			{
				const float a = -glm::half_pi<float>() + glm::pi<float>() * static_cast<float>(k) / Turn;
				chairs.Path.push_back(o.At(12.0f + std::cos(a) * 2.4f, High, 1.0f + std::sin(a) * 2.4f));
			}

			for (int k = 0; k <= Turn; ++k)
			{
				const float a = glm::half_pi<float>() + glm::pi<float>() * static_cast<float>(k) / Turn;
				chairs.Path.push_back(o.At(-12.0f + std::cos(a) * 2.4f, High, 1.0f + std::sin(a) * 2.4f));
			}

			for (std::size_t k = 0; k < chairs.Path.size(); ++k)
			{
				Bar(o.M, chairs.Path[k], chairs.Path[(k + 1) % chairs.Path.size()], 0.035f, EnvBlackPaint, 4);
			}

			const glm::mat3 one(1.0f);
			Bar(chairs.Mesh, { 0, 0, 0 }, { 0, -2.3f, 0 }, 0.05f, EnvMetalDark);
			chairs.Mesh.Box({ 0, -2.9f, 0 }, { 0.85f, 0.05f, 0.35f }, one, EnvRedPaint);
			chairs.Mesh.Box({ 0, -2.5f, 0.34f }, { 0.85f, 0.35f, 0.05f }, one, EnvRedPaint);

			for (const float x : { -0.42f, 0.42f })
			{
				// Two skiers.
				chairs.Mesh.Box({ x, -2.45f, 0.05f }, { 0.22f, 0.36f, 0.16f }, one, x > 0.0f ? EnvSignBlue : EnvCraneYellow);
				chairs.Mesh.Box({ x, -1.95f, 0.05f }, { 0.13f, 0.14f, 0.13f }, one, EnvBlackPaint);
				chairs.Mesh.Box({ x, -3.4f, -0.45f }, { 0.07f, 0.03f, 0.9f }, one, EnvWhitePaint);
				Bar(chairs.Mesh, { x, -2.85f, -0.3f }, { x, -3.35f, -0.4f }, 0.09f, EnvBlackPaint);
			}

			sink.Move(std::move(chairs));

			// The hire hut with skis stuck in the snow in front of it.
			o.Box({ 5.5f, 1.4f, 4.4f }, { 3.0f, 1.4f, 1.6f }, EnvWood);
			o.Gable({ 5.5f, 2.8f, 4.4f }, 3.6f, 2.3f, 1.5f, EnvSnow, EnvWood);
			o.Box({ 5.5f, 1.6f, 2.76f }, { 1.6f, 0.6f, 0.05f }, EnvWindowWarm);
			constexpr int paints[] = { EnvRedPaint, EnvSignBlue, EnvCraneYellow, EnvAccent, EnvWhitePaint };

			for (int k = 0; k < 11; ++k)
			{
				const float x = -9.0f + 1.05f * static_cast<float>(k);
				o.Beam({ x, 0.0f, -4.6f }, { x + 0.12f * static_cast<float>((pick >> k) & 1u), 1.8f, -4.4f }, 0.06f, paints[(pick + static_cast<std::uint32_t>(k)) % 5u], 4);
			}

			o.People(-4.0f, 0.05f, -3.0f, pick);
			sink.Light(o.At(5.5f, 2.4f, 0.8f), { 1.0f, 0.7f, 0.4f }, 260.0f, 13.0f);
		}

		void IceRink(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(13.0f, 7.5f, EnvSnow);
			o.Box({ 0, 0.02f, 0 }, { 11.0f, 0.08f, 5.6f }, EnvWhitePaint);

			for (const float z : { -5.7f, 5.7f })
			{
				o.Box({ 0, 0.5f, z }, { 11.2f, 0.5f, 0.09f }, EnvSignBlue);
				o.Box({ 0, 1.04f, z }, { 11.2f, 0.06f, 0.13f }, EnvRedPaint);
			}

			for (const float x : { -11.1f, 11.1f })
			{
				o.Box({ x, 0.5f, 0 }, { 0.09f, 0.5f, 5.7f }, EnvSignBlue);
				o.Box({ x, 1.04f, 0 }, { 0.13f, 0.06f, 5.7f }, EnvRedPaint);
			}

			// Skaters going round, each at their own distance.
			SceneryMover skater = o.Mover("Skaters", { 0, 0, 0 });
			skater.Closed = true;
			skater.Speed = 4.4f;
			skater.Count = 5;
			skater.Gap = 5.4f;
			skater.Lift = 0.1f;

			for (int k = 0; k < 20; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / 20.0f;
				skater.Path.push_back(o.At(std::cos(a) * 9.0f, 0.0f, std::sin(a) * 3.9f));
			}

			const glm::mat3 one(1.0f);
			skater.Mesh.Box({ 0, 1.15f, 0 }, { 0.24f, 0.36f, 0.16f }, one, pick % 2u ? EnvRedPaint : EnvCraneYellow);
			skater.Mesh.Box({ 0, 1.68f, -0.04f }, { 0.13f, 0.15f, 0.14f }, one, EnvStucco);
			skater.Mesh.Box({ 0, 1.82f, -0.04f }, { 0.15f, 0.07f, 0.16f }, one, EnvSignBlue);
			Bar(skater.Mesh, { -0.12f, 0.85f, 0 }, { -0.16f, 0.1f, -0.28f }, 0.09f, EnvBlackPaint);
			Bar(skater.Mesh, { 0.12f, 0.85f, 0 }, { 0.18f, 0.1f, 0.4f }, 0.09f, EnvBlackPaint);
			Bar(skater.Mesh, { -0.26f, 1.4f, 0 }, { -0.62f, 1.05f, 0.2f }, 0.07f, EnvRedPaint);
			Bar(skater.Mesh, { 0.26f, 1.4f, 0 }, { 0.62f, 1.05f, -0.2f }, 0.07f, EnvRedPaint);
			sink.Move(std::move(skater));

			// Strings of bulbs overhead.
			for (const float x : { -11.0f, 0.0f, 11.0f })
			{
				for (const float z : { -6.0f, 6.0f })
				{
					o.Post(x, z, 0, 5.2f, 0.09f, EnvWoodDark);
				}

				for (int k = 1; k < 12; ++k)
				{
					const float t = static_cast<float>(k) / 12.0f;
					o.Box({ x, 5.1f - 3.6f * t * (1.0f - t), -6.0f + 12.0f * t }, glm::vec3(0.11f), k % 2 ? EnvNeonYellow : EnvLampHead);
				}

				for (int k = 0; k < 12; ++k)
				{
					const auto wire = [&](int n) { const float t = static_cast<float>(n) / 12.0f; return glm::vec3(x, 5.16f - 3.6f * t * (1.0f - t), -6.0f + 12.0f * t); };
					o.Beam(wire(k), wire(k + 1), 0.025f, EnvBlackPaint, 4);
				}
			}

			o.People(-5.0f, 0.05f, 6.6f, pick);
			o.People(3.0f, 0.05f, 6.6f, pick / 3u);
			sink.Light(o.At(0, 4.6f, 0), { 1.0f, 0.85f, 0.6f }, 500.0f, 20.0f);
		}

		// --- The docks ---

		void DryDock(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(17.0f, 7.0f, EnvConcreteDark);
			// A trawler up on blocks, half painted.
			std::vector<std::vector<glm::vec3>> hull;
			constexpr int Rows = 14;

			for (int row = 0; row <= Rows; ++row)
			{
				const float t = static_cast<float>(row) / Rows;
				const float x = -13.0f + 26.0f * t;
				const float beam = 3.7f * std::pow(std::sin(glm::clamp(0.12f + t * 0.88f, 0.0f, 1.0f) * glm::pi<float>() * 0.94f + 0.06f), 0.45f);
				const float sheer = 6.6f + 2.4f * (t - 0.45f) * (t - 0.45f) * 4.0f;
				const float keel = 1.3f + (t > 0.85f ? (t - 0.85f) * 14.0f : 0.0f);
				std::vector<glm::vec3> ring;

				for (const glm::vec2 q : { glm::vec2(-1.0f, 1.0f), glm::vec2(-0.92f, 0.55f), glm::vec2(-0.6f, 0.16f), glm::vec2(0.0f, 0.0f), glm::vec2(0.6f, 0.16f), glm::vec2(0.92f, 0.55f), glm::vec2(1.0f, 1.0f) })
				{
					ring.push_back(o.At(x, glm::mix(keel, sheer, q.y), q.x * beam));
				}

				hull.push_back(std::move(ring));
			}

			o.M.Loft(hull, pick % 2u ? EnvContainer1 : EnvContainer0, true, true);
			o.Box({ -0.5f, 1.05f, 0 }, { 11.0f, 0.4f, 0.4f }, EnvRust);
			o.Box({ -4.5f, 8.2f, 0 }, { 3.0f, 1.9f, 2.2f }, EnvWhitePaint);
			o.Box({ -4.5f, 9.0f, -2.22f }, { 2.6f, 0.5f, 0.05f }, EnvWindowWarm);
			o.Box({ -4.5f, 10.2f, 0 }, { 3.3f, 0.12f, 2.5f }, EnvRedPaint);
			o.Beam({ -6.0f, 10.0f, 0 }, { -6.0f, 13.6f, 0 }, 0.42f, EnvBlackPaint, 12);
			o.Beam({ 4.0f, 6.0f, 0 }, { 4.0f, 14.0f, 0 }, 0.16f, EnvCraneYellow);
			o.Beam({ 4.0f, 8.0f, 0 }, { 10.0f, 12.0f, 0 }, 0.12f, EnvCraneYellow);
			o.Box({ -0.5f, 6.75f, 0 }, { 11.0f, 0.08f, 2.9f }, EnvWoodDark);

			for (const float x : { -9.0f, -3.0f, 3.0f, 9.0f })
			{
				o.Box({ x, 0.6f, 0 }, { 0.45f, 0.6f, 1.6f }, EnvWood);

				for (const float z : { -1.0f, 1.0f })
				{
					o.Beam({ x, 0.0f, z * 6.0f }, { x, 4.4f, z * 3.3f }, 0.15f, EnvWood);
				}
			}

			// Scaffold with welders at work.
			for (int k = 0; k <= 4; ++k)
			{
				o.Post(-6.0f + 3.0f * static_cast<float>(k), -5.0f, 0, 5.4f, 0.06f, EnvMetal);
			}

			o.Box({ 0, 2.6f, -4.7f }, { 6.2f, 0.06f, 0.55f }, EnvWood);
			o.Box({ 0, 4.8f, -4.7f }, { 6.2f, 0.06f, 0.55f }, EnvWood);
			o.Box({ 1.6f, 3.2f, -2.85f }, glm::vec3(0.14f), EnvNeonCyan); // At the plates.
			sink.Light(o.At(1.6f, 3.4f, -5.2f), { 0.5f, 0.75f, 1.0f }, 520.0f, 16.0f);
		}

		void FishMarket(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(13.0f, 6.5f, EnvConcrete);
			constexpr int cloth[] = { EnvRedPaint, EnvSignBlue, EnvSignGreen, EnvCraneYellow };

			for (int k = 0; k < 4; ++k)
			{
				const float x = -9.4f + 6.2f * static_cast<float>(k);
				o.Box({ x, 0.75f, -1.2f }, { 2.4f, 0.1f, 1.0f }, EnvMetal);
				o.Box({ x, 0.35f, -1.2f }, { 2.2f, 0.35f, 0.8f }, EnvWhitePaint);

				for (const float side : { -2.4f, 2.4f })
				{
					o.Post(x + side, -2.4f, 0, 3.0f, 0.06f, EnvMetalDark);
					o.Post(x + side, 0.8f, 0, 3.6f, 0.06f, EnvMetalDark);
				}

				// Striped awnings, and the catch laid out in rows on ice.
				const int paint = cloth[(pick + static_cast<std::uint32_t>(k)) % 4u];
				const glm::vec3 normal = o.R * glm::vec3(0, 1, -0.2f);

				for (int s = 0; s < 6; ++s)
				{
					const float x0 = x - 2.7f + 0.9f * static_cast<float>(s);
					o.M.Quad(o.At(x0, 2.9f, -2.7f), o.At(x0 + 0.9f, 2.9f, -2.7f), o.At(x0 + 0.9f, 3.6f, 0.9f), o.At(x0, 3.6f, 0.9f), s % 2 ? EnvWhitePaint : paint, &normal);
				}

				const glm::vec3 under = -normal;
				o.M.Quad(o.At(x - 2.7f, 2.9f, -2.7f), o.At(x + 2.7f, 2.9f, -2.7f), o.At(x + 2.7f, 3.6f, 0.9f), o.At(x - 2.7f, 3.6f, 0.9f), EnvWhitePaint, &under);

				for (int f = 0; f < 12; ++f)
				{
					o.Box({ x - 1.95f + 0.78f * static_cast<float>(f % 6), 0.9f, f < 6 ? -1.6f : -0.8f }, { 0.27f, 0.06f, 0.1f }, f % 3 ? EnvMetal : EnvRoofTerracotta, 0.3f);
				}

				o.Box({ x, 3.2f, -1.0f }, { 0.4f, 0.05f, 0.05f }, EnvLampHead);
			}

			sink.Light(o.At(-6.0f, 2.6f, -1.4f), { 1.0f, 0.85f, 0.6f }, 300.0f, 13.0f);
			sink.Light(o.At(6.0f, 2.6f, -1.4f), { 1.0f, 0.85f, 0.6f }, 300.0f, 13.0f);
			o.People(-6.2f, 0.05f, -3.6f, pick);
			o.People(6.0f, 0.05f, -3.8f, pick / 3u);
			// Pots, buoys and the sign.
			for (int k = 0; k < 6; ++k)
			{
				o.Box({ -9.0f + 1.4f * static_cast<float>(k), 0.4f, 4.4f }, { 0.6f, 0.35f, 0.5f }, EnvWoodDark);

				if (k % 2)
				{
					o.Box({ -9.0f + 1.4f * static_cast<float>(k), 1.1f, 4.4f }, { 0.55f, 0.35f, 0.46f }, EnvWoodDark);
				}

				o.M.Lathe({ { 0.0f, -0.35f }, { 0.3f, -0.2f }, { 0.36f, 0.05f }, { 0.1f, 0.42f }, { 0.0f, 0.44f } }, 10, k % 2 ? EnvRedPaint : EnvCraneYellow, o.At(2.0f + 1.2f * static_cast<float>(k), 0.4f, 4.4f));
			}

			o.Post(-4.4f, 1.6f, 0, 4.6f, 0.1f, EnvMetalDark);
			o.Post(4.4f, 1.6f, 0, 4.6f, 0.1f, EnvMetalDark);
			o.Box({ 0, 5.1f, 1.6f }, { 5.4f, 0.85f, 0.12f }, EnvBlackPaint);
			o.Sign("FISH MARKET", { 0, 5.1f, 1.42f }, 10.0f, 1.2f, EnvNeonCyan);
		}

		// --- Tuscany ---

		void Piazza(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(12.0f, 8.0f, EnvStucco);
			// A fountain in the middle and market umbrellas round it.
			o.M.Lathe({ { 0.0f, 0.05f }, { 3.2f, 0.05f }, { 3.3f, 0.8f }, { 2.9f, 0.8f }, { 2.85f, 0.5f }, { 0.0f, 0.5f } }, 24, EnvConcrete, o.At(0, 0, 0));
			o.M.Cylinder(o.At(0, 0.56f, 0), Up, 2.84f, 0.05f, 24, EnvWater, EnvWater);
			o.M.Lathe({ { 0.0f, 0.5f }, { 0.4f, 0.6f }, { 0.25f, 1.6f }, { 1.4f, 2.0f }, { 1.45f, 2.2f }, { 0.25f, 2.1f }, { 0.2f, 3.0f }, { 0.65f, 3.2f }, { 0.68f, 3.35f }, { 0.0f, 3.4f } }, 18, EnvConcrete, o.At(0, 0, 0));

			for (int k = 0; k < 8; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / 8.0f;
				const glm::vec3 out(std::cos(a), 0, std::sin(a));
				o.Beam(out * 1.4f + glm::vec3(0, 2.15f, 0), out * 2.0f + glm::vec3(0, 0.6f, 0), 0.06f, EnvWhitePaint, 5);
			}

			constexpr int cloth[] = { EnvStucco, EnvRedPaint, EnvRoofGreen, EnvCraneYellow };

			for (int k = 0; k < 6; ++k)
			{
				const float x = k < 3 ? -8.6f : 8.6f;
				const float z = -4.6f + 4.2f * static_cast<float>(k % 3);
				o.Parasol(x, 0.05f, z, cloth[(pick + static_cast<std::uint32_t>(k)) % 4u]);
				o.M.Cylinder(o.At(x, 0.75f, z), Up, 0.65f, 0.04f, 12, EnvWood, EnvWhitePaint);

				for (const float side : { -1.1f, 1.1f })
				{
					o.Box({ x + side, 0.45f, z }, { 0.22f, 0.04f, 0.22f }, EnvWoodDark);
					o.Box({ x + side * 1.18f, 0.75f, z }, { 0.03f, 0.35f, 0.22f }, EnvWoodDark);
					o.Post(x + side, z, 0, 0.45f, 0.05f, EnvWoodDark);
				}
			}

			o.People(-4.2f, 0.05f, 5.4f, pick);
			o.People(4.2f, 0.05f, 5.4f, pick / 3u);

			// Pots of flowers along the road side.
			for (int k = 0; k < 7; ++k)
			{
				const float x = -9.0f + 3.0f * static_cast<float>(k);
				o.M.Lathe({ { 0.0f, 0.0f }, { 0.35f, 0.0f }, { 0.55f, 0.7f }, { 0.0f, 0.7f } }, 10, EnvRoofTerracotta, o.At(x, 0.05f, -7.0f));
				o.M.Lathe({ { 0.0f, 0.6f }, { 0.6f, 0.8f }, { 0.5f, 1.2f }, { 0.0f, 1.35f } }, 8, k % 2 ? EnvBlossom : EnvLeafLight, o.At(x, 0.05f, -7.0f));
			}
		}

		void Winery(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.Pad(13.0f, 8.0f, EnvEarth);
			o.Box({ 2.0f, 2.6f, 4.2f }, { 9.5f, 2.6f, 3.4f }, EnvStucco);
			o.Gable({ 2.0f, 5.2f, 4.2f }, 10.0f, 4.1f, 1.8f, EnvRoofTerracotta, EnvStucco);

			for (int k = 0; k < 5; ++k)
			{
				// Arched doors.
				const float x = -5.0f + 3.5f * static_cast<float>(k);
				o.Box({ x, 1.3f, 0.78f }, { 1.05f, 1.3f, 0.05f }, EnvWoodDark);
				o.M.Cylinder(o.At(x, 2.6f, 0.78f), o.R * glm::vec3(0, 0, 1), 1.05f, 0.05f, 20, EnvWoodDark, EnvWoodDark);
				o.Box({ x + 1.75f, 4.0f, 0.77f }, { 0.35f, 0.5f, 0.04f }, (pick >> k) & 1u ? EnvWindowWarm : EnvGlassDark);
			}

			// Barrels on their sides, three high.
			for (int row = 0; row < 3; ++row)
			{
				for (int k = 0; k < 4 - row; ++k)
				{
					const glm::vec3 c(-10.6f + 1.5f * (static_cast<float>(k) + 0.5f * static_cast<float>(row)), 0.75f + 1.28f * static_cast<float>(row), -2.4f);
					o.Beam(c - glm::vec3(0, 0, 1.0f), c + glm::vec3(0, 0, 1.0f), 0.72f, EnvWood, 14);

					for (const float z : { -0.75f, 0.75f })
					{
						o.Beam(c + glm::vec3(0, 0, z - 0.06f), c + glm::vec3(0, 0, z + 0.06f), 0.745f, EnvMetalDark, 14);
					}
				}
			}

			// A long table under a pergola of vines.
			for (const float x : { 0.5f, 4.5f, 8.5f })
			{
				o.Post(x, -5.4f, 0, 2.9f, 0.1f, EnvWood);
				o.Post(x, -1.6f, 0, 2.9f, 0.1f, EnvWood);
				o.Box({ x, 2.95f, -3.5f }, { 0.09f, 0.09f, 2.4f }, EnvWood);
			}

			o.Box({ 4.5f, 3.15f, -3.5f }, { 4.6f, 0.16f, 2.2f }, EnvVine);
			o.Box({ 4.5f, 0.8f, -3.5f }, { 3.6f, 0.06f, 0.55f }, EnvWhitePaint);
			o.Box({ 4.5f, 0.45f, -4.5f }, { 3.4f, 0.05f, 0.2f }, EnvWood);

			for (const float x : { 1.7f, 7.3f })
			{
				o.Box({ x, 0.38f, -3.5f }, { 0.07f, 0.37f, 0.4f }, EnvWoodDark);
				o.Box({ x, 0.2f, -4.5f }, { 0.06f, 0.21f, 0.16f }, EnvWoodDark);
			}
			o.People(3.0f, 0.05f, -2.4f, pick);
		}

		void Windmill(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			Plot o(sink, p, yaw);
			o.M.Lathe({ { 4.3f, -3.0f }, { 4.0f, 0.0f }, { 3.0f, 9.5f }, { 0.0f, 9.5f } }, 18, EnvStucco, p);
			o.M.Cone(p + Up * 9.5f, Up, 3.6f, 0.1f, 2.6f, 18, EnvRoofTerracotta);
			o.Box({ 0, 1.2f, -3.95f }, { 0.75f, 1.2f, 0.12f }, EnvWoodDark);
			o.Box({ 0, 5.2f, -3.42f }, { 0.45f, 0.6f, 0.12f }, EnvWindowWarm);
			o.Beam({ 0, 9.0f, -2.6f }, { 0, 9.0f, -4.1f }, 0.22f, EnvWoodDark);
			SceneryMover sails = o.Mover("Windmill sails", { 0, 9.0f, -4.2f });
			sails.Axis = o.R * glm::vec3(0, 0, 1);
			sails.Spin = 0.55f + 0.1f * static_cast<float>(pick % 3u);

			for (int k = 0; k < 4; ++k)
			{
				const float a = glm::half_pi<float>() * static_cast<float>(k);
				const glm::vec3 out(std::cos(a), std::sin(a), 0);
				const glm::vec3 across(-out.y, out.x, 0);
				const glm::mat3 frame(across, out, glm::cross(across, out));
				Bar(sails.Mesh, glm::vec3(0.0f), out * 7.2f, 0.1f, EnvWoodDark);
				sails.Mesh.Box(out * 4.4f + across * 0.85f, { 0.8f, 2.7f, 0.025f }, frame, EnvWhitePaint);

				for (int bar = 0; bar < 5; ++bar)
				{
					sails.Mesh.Box(out * (1.8f + 1.3f * static_cast<float>(bar)) + across * 0.85f, { 0.86f, 0.04f, 0.05f }, frame, EnvWood);
				}
			}

			sink.Move(std::move(sails));
		}

		constexpr LocalPlace ForestPlaces[] = { { "sawmill", 14.0f, 8.0f, 7.0f, Sawmill }, { "camp", 11.0f, 7.0f, 6.0f, Camp }, { "lumber yard", 13.0f, 8.0f, 6.0f, LumberYard }, { "lookout", 4.5f, 4.5f, 9.0f, Lookout } };
		constexpr LocalPlace CoastPlaces[] = { { "pool", 13.0f, 8.0f, 6.0f, PoolTerrace }, { "surf shack", 9.0f, 5.5f, 5.0f, SurfShack }, { "big wheel", 13.5f, 6.0f, 9.0f, BigWheel }, { "beach court", 12.0f, 6.5f, 5.0f, BeachCourt } };
		constexpr LocalPlace DesertPlaces[] = { { "motel", 16.0f, 8.5f, 6.0f, Motel }, { "wind pump", 9.0f, 6.0f, 6.0f, WindPumps }, { "mine", 11.0f, 7.5f, 9.0f, MineHead } };
		constexpr LocalPlace AlpinePlaces[] = { { "ski lift", 15.0f, 6.5f, 6.0f, SkiLift }, { "ice rink", 13.0f, 7.5f, 6.0f, IceRink } };
		constexpr LocalPlace HarborPlaces[] = { { "dry dock", 17.0f, 7.0f, 6.0f, DryDock }, { "fish market", 13.0f, 6.5f, 4.5f, FishMarket } };
		constexpr LocalPlace ItalianPlaces[] = { { "piazza", 12.0f, 8.0f, 5.0f, Piazza }, { "windmill", 7.5f, 5.0f, 10.0f, Windmill }, { "winery", 13.0f, 8.0f, 6.0f, Winery } };

	} // namespace

	std::span<const LocalPlace> LocalPlacesOf(Scenery kind)
	{
		switch (kind)
		{
		case Scenery::Forest:
			return ForestPlaces;
		case Scenery::Tropical:
			return CoastPlaces;
		case Scenery::Canyon:
			return DesertPlaces;
		case Scenery::Alpine:
			return AlpinePlaces;
		case Scenery::Harbor:
			return HarborPlaces;
		case Scenery::Italian:
			return ItalianPlaces;
		default:
			return {};
		}
	}

} // namespace TakedownRush
