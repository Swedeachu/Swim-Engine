#include "Game/Racing/SceneryProps.h"

#include "Game/Racing/RacingTextures.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace Game::Racing
{

	namespace
	{

		glm::mat3 RotY(float yaw)
		{
			const float c = std::cos(yaw);
			const float s = std::sin(yaw);
			return glm::mat3(glm::vec3(c, 0.0f, -s), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(s, 0.0f, c));
		}

		// Yaw that turns local -Z (forward) to a horizontal direction.
		float YawOf(const glm::vec3& forward)
		{
			return std::atan2(-forward.x, -forward.z);
		}

		struct Rng
		{
			std::mt19937 Gen;

			explicit Rng(std::uint32_t seed) : Gen(seed) {}

			float Range(float a, float b) { return std::uniform_real_distribution<float>(a, b)(Gen); }

			int Int(int a, int b) { return std::uniform_int_distribution<int>(a, b)(Gen); }

			bool Chance(float p) { return Range(0.0f, 1.0f) < p; }
		};

		// --- Vegetation -------------------------------------------------------------------

		void Pine(FlatMesh& m, const glm::vec3& p, float h, bool snow, int leaf)
		{
			m.Cylinder(p + glm::vec3(0, h * 0.12f, 0), { 0, 1, 0 }, h * 0.035f, h * 0.12f, 5, EnvTrunk, EnvTrunk);
			const float r = h * 0.28f;

			for (int i = 0; i < 3; ++i)
			{
				const float t = static_cast<float>(i) / 3.0f;
				const float y = h * (0.18f + 0.26f * t);
				const float rr = r * (1.0f - 0.28f * t);
				m.Cone(p + glm::vec3(0, y, 0), { 0, 1, 0 }, rr, 0.0f, h * 0.42f, 7, leaf);

				if (snow)
				{
					m.Cone(p + glm::vec3(0, y + h * 0.27f, 0), { 0, 1, 0 }, rr * 0.36f, 0.0f, h * 0.15f, 7, EnvSnow);
				}
			}
		}

		void RoundTree(FlatMesh& m, const glm::vec3& p, float h, int leaf, float width = 1.0f)
		{
			m.Cylinder(p + glm::vec3(0, h * 0.22f, 0), { 0, 1, 0 }, h * 0.045f, h * 0.22f, 5, EnvTrunk, EnvTrunk);
			const float r = h * 0.32f * width;
			m.Lathe({ { 0.0f, h * 0.35f }, { r * 0.8f, h * 0.42f }, { r, h * 0.6f }, { r * 0.85f, h * 0.82f }, { r * 0.35f, h * 0.97f }, { 0.0f, h } }, 7, leaf, p);
		}

		void Cypress(FlatMesh& m, const glm::vec3& p, float h)
		{
			m.Cylinder(p + glm::vec3(0, h * 0.05f, 0), { 0, 1, 0 }, h * 0.03f, h * 0.05f, 5, EnvTrunk, EnvTrunk);
			const float r = h * 0.11f;
			m.Lathe({ { 0.0f, h * 0.06f }, { r * 0.8f, h * 0.12f }, { r, h * 0.35f }, { r * 0.8f, h * 0.7f }, { r * 0.3f, h * 0.93f }, { 0.0f, h } }, 6, EnvLeafDark, p);
		}

		void Palm(FlatMesh& m, const glm::vec3& p, float h, float lean, float yaw)
		{
			// A trunk of leaning, narrowing segments.
			const glm::vec3 dir = RotY(yaw) * glm::vec3(0, 0, -1);
			glm::vec3 a = p;
			const int segments = 6;

			for (int i = 0; i < segments; ++i)
			{
				const float t = static_cast<float>(i + 1) / segments;
				const glm::vec3 b = p + glm::vec3(0, h * t, 0) + dir * (lean * t * t * h);
				const glm::vec3 along = b - a;
				const float r = h * (0.03f - 0.008f * t);
				m.Box((a + b) * 0.5f, { r, glm::length(along) * 0.5f + 0.05f, r }, Basis(glm::cross(along, dir), along), EnvTrunk);
				a = b;
			}

			// Fronds: drooping blades around the crown, and coconuts.
			const glm::vec3 top = a;

			for (int k = 0; k < 8; ++k)
			{
				const float ang = glm::two_pi<float>() * static_cast<float>(k) / 8.0f + 0.3f * static_cast<float>(k % 2);
				const glm::vec3 out(std::cos(ang), 0.0f, std::sin(ang));
				const glm::vec3 side(-out.z, 0.0f, out.x);
				const float len = h * 0.42f;
				const glm::vec3 mid = top + out * len * 0.5f + glm::vec3(0, h * 0.04f, 0);
				const glm::vec3 tip = top + out * len + glm::vec3(0, -h * 0.16f, 0);
				const glm::vec3 up(0, 1, 0);
				m.Tri(top, mid + side * h * 0.07f, tip, EnvPalmLeaf, &up);
				m.Tri(top, tip, mid - side * h * 0.07f, EnvPalmLeaf, &up);
			}

			for (int k = 0; k < 3; ++k)
			{
				const float ang = static_cast<float>(k) * 2.1f;
				m.Box(top + glm::vec3(std::cos(ang) * 0.25f, -0.3f, std::sin(ang) * 0.25f), glm::vec3(0.16f), glm::mat3(1.0f), EnvTrunk);
			}
		}

		void Cactus(FlatMesh& m, const glm::vec3& p, float h, float yaw)
		{
			const glm::mat3 r = RotY(yaw);
			m.Cylinder(p + glm::vec3(0, h * 0.5f, 0), { 0, 1, 0 }, h * 0.07f, h * 0.5f, 6, EnvCactus, EnvCactus);

			for (const float side : { 1.0f, -1.0f })
			{
				const float y = h * (side > 0 ? 0.45f : 0.6f);
				const glm::vec3 out = r * glm::vec3(side, 0, 0);
				m.Cylinder(p + out * h * 0.13f + glm::vec3(0, y, 0), out, h * 0.05f, h * 0.08f, 6, EnvCactus, EnvCactus);
				m.Cylinder(p + out * h * 0.2f + glm::vec3(0, y + h * 0.13f, 0), { 0, 1, 0 }, h * 0.05f, h * 0.15f, 6, EnvCactus, EnvCactus);
			}
		}

		void Bush(FlatMesh& m, const glm::vec3& p, float s, int leaf)
		{
			m.Lathe({ { 0.0f, 0.0f }, { s, s * 0.3f }, { s * 0.9f, s * 0.75f }, { 0.0f, s * 1.1f } }, 6, leaf, p);
		}

		void Rock(FlatMesh& m, const glm::vec3& p, float s, Rng& rng, int swatch)
		{
			for (int i = 0; i < 2; ++i)
			{
				const glm::mat3 rot = glm::mat3(glm::rotate(glm::mat4(1.0f), rng.Range(0.0f, 6.28f), glm::normalize(glm::vec3(rng.Range(-1.0f, 1.0f), 2.0f, rng.Range(-1.0f, 1.0f)))));
				const glm::vec3 half = glm::vec3(rng.Range(0.6f, 1.0f), rng.Range(0.4f, 0.7f), rng.Range(0.6f, 1.0f)) * s;
				m.Box(p + glm::vec3(rng.Range(-0.3f, 0.3f) * s, half.y * 0.4f, rng.Range(-0.3f, 0.3f) * s), half, rot, swatch);
			}
		}

		// --- Structures --------------------------------------------------------------------

		// A hip roof (pyramid when square) over a w x d rectangle.
		void HipRoof(FlatMesh& m, const glm::vec3& base, float hw, float hd, float height, const glm::mat3& r, int swatch, float overhang = 0.6f)
		{
			hw += overhang;
			hd += overhang;
			const float ridge = std::max(0.0f, hw - hd);
			const float ridgeZ = std::max(0.0f, hd - hw);
			const glm::vec3 c0 = base + r * glm::vec3(-hw, 0, -hd);
			const glm::vec3 c1 = base + r * glm::vec3(hw, 0, -hd);
			const glm::vec3 c2 = base + r * glm::vec3(hw, 0, hd);
			const glm::vec3 c3 = base + r * glm::vec3(-hw, 0, hd);
			const glm::vec3 t0 = base + r * glm::vec3(-ridge, height, -ridgeZ);
			const glm::vec3 t1 = base + r * glm::vec3(ridge, height, ridgeZ);
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 centre = base + glm::vec3(0, height * 0.3f, 0);
			const auto face = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
			{
				const glm::vec3 out = (a + b + c) / 3.0f - centre + up * 0.01f;
				m.Tri(a, b, c, swatch, &out);
			};

			if (ridge > 0.0f || ridgeZ > 0.0f)
			{
				const bool alongX = ridge > 0.0f;
				// Two trapezoids and two triangles.
				if (alongX)
				{
					face(c0, c1, t1);
					face(c0, t1, t0);
					face(c2, c3, t0);
					face(c2, t0, t1);
					face(c1, c2, t1);
					face(c3, c0, t0);
				}
				else
				{
					face(c1, c2, t1);
					face(c1, t1, t0);
					face(c3, c0, t0);
					face(c3, t0, t1);
					face(c0, c1, t0);
					face(c2, c3, t1);
				}
			}
			else
			{
				face(c0, c1, t0);
				face(c1, c2, t0);
				face(c2, c3, t0);
				face(c3, c0, t0);
			}

			// Underside so it reads from below.
			const glm::vec3 down(0, -1, 0);
			m.Quad(c0, c1, c2, c3, EnvRoofDark, &down);
		}

		// Facade walls: tiles of the atlas quadrant, split at module boundaries.
		void FacadeWall(UvMesh& u, const glm::vec3& bottomLeft, const glm::vec3& right, float length, float height, int style)
		{
			const glm::vec2 origin = FacadeOrigin(style);
			const glm::vec3 up(0, 1, 0);

			for (float x = 0.0f; x < length - 0.01f; x += FacadeTileWidth)
			{
				const float x1 = std::min(length, x + FacadeTileWidth);
				const float u0 = 0.0f;
				const float u1 = (x1 - x) / FacadeTileWidth * 0.5f;

				for (float y = 0.0f; y < height - 0.01f; y += FacadeTileHeight)
				{
					const float y1 = std::min(height, y + FacadeTileHeight);
					// v = 0 is the top of a module; the partial top floor shows its lower part.
					const float v1 = 0.5f;
					const float v0 = 0.5f - (y1 - y) / FacadeTileHeight * 0.5f;
					const glm::vec3 a = bottomLeft + right * x + up * y;
					const glm::vec3 b = bottomLeft + right * x1 + up * y;
					const glm::vec3 c = bottomLeft + right * x1 + up * y1;
					const glm::vec3 d = bottomLeft + right * x + up * y1;
					u.Quad(a, b, c, d, origin + glm::vec2(u0, v1), origin + glm::vec2(u1, v1), origin + glm::vec2(u1, v0), origin + glm::vec2(u0, v0));
				}
			}
		}

		enum class Roof
		{
			Flat,
			Hip,
			Pagoda,
		};

		void Building(PropSink& s, const glm::vec3& base, float yaw, float w, float d, float h, int style, Roof roof, int roofSwatch)
		{
			UvMesh& u = s.Facade(base);
			FlatMesh& m = s.Flat(base);
			const glm::mat3 r = RotY(yaw);
			const glm::vec3 ax = r * glm::vec3(1, 0, 0);
			const glm::vec3 az = r * glm::vec3(0, 0, 1);
			const float hw = w * 0.5f;
			const float hd = d * 0.5f;
			const glm::vec3 b = base - glm::vec3(0, 1.0f, 0); // Sunk a little into the ground.
			const float wall = h + 1.0f;
			// +Z face (seen from +Z: right is +X), then +X, -Z, -X.
			FacadeWall(u, b - ax * hw + az * hd, ax, w, wall, style);
			FacadeWall(u, b + ax * hw + az * hd, -az, d, wall, style);
			FacadeWall(u, b + ax * hw - az * hd, -ax, w, wall, style);
			FacadeWall(u, b - ax * hw - az * hd, az, d, wall, style);
			const glm::vec3 top = base + glm::vec3(0, h, 0);

			switch (roof)
			{
			case Roof::Flat:
				m.Box(top + glm::vec3(0, 0.15f, 0), { hw, 0.15f, hd }, r, roofSwatch);
				// Parapet and a roof unit.
				m.Box(top + ax * (hw - 0.2f) + glm::vec3(0, 0.6f, 0), { 0.2f, 0.6f, hd }, r, EnvConcrete);
				m.Box(top - ax * (hw - 0.2f) + glm::vec3(0, 0.6f, 0), { 0.2f, 0.6f, hd }, r, EnvConcrete);
				m.Box(top + az * (hd - 0.2f) + glm::vec3(0, 0.6f, 0), { hw, 0.6f, 0.2f }, r, EnvConcrete);
				m.Box(top - az * (hd - 0.2f) + glm::vec3(0, 0.6f, 0), { hw, 0.6f, 0.2f }, r, EnvConcrete);
				if (w > 10.0f)
				{
					m.Box(top + glm::vec3(0, 1.4f, 0) + ax * (hw * 0.3f), { 2.0f, 1.4f, 1.6f }, r, EnvMetal);
				}
				break;
			case Roof::Hip:
				HipRoof(m, top, hw, hd, std::min(w, d) * 0.32f, r, roofSwatch);
				break;
			case Roof::Pagoda:
			{
				// Layered flared eaves.
				HipRoof(m, top, hw, hd, std::min(w, d) * 0.22f, r, roofSwatch, 1.6f);
				m.Box(top + glm::vec3(0, std::min(w, d) * 0.22f + 0.5f, 0), { 0.3f, 0.6f, 0.3f }, r, EnvRedPaint);
				break;
			}
			}
		}

		void Pagoda(PropSink& s, const glm::vec3& base, float yaw, float size, int tiers)
		{
			FlatMesh& m = s.Flat(base);
			const glm::mat3 r = RotY(yaw);
			float y = 0.0f;
			float half = size;

			m.Box(base + glm::vec3(0, 0.6f, 0), { half + 1.5f, 0.6f, half + 1.5f }, r, EnvConcrete);
			y = 1.2f;

			for (int t = 0; t < tiers; ++t)
			{
				const float storey = 4.0f - 0.3f * static_cast<float>(t);
				m.Box(base + glm::vec3(0, y + storey * 0.5f, 0), { half, storey * 0.5f, half }, r, EnvRedPaint);
				// Lattice windows on each face.
				for (int f = 0; f < 4; ++f)
				{
					const glm::mat3 rf = r * RotY(glm::half_pi<float>() * static_cast<float>(f));
					m.Box(base + rf * glm::vec3(0, y + storey * 0.55f, half + 0.02f), { half * 0.45f, storey * 0.28f, 0.03f }, rf, EnvWindowWarm);
				}
				y += storey;
				HipRoof(m, base + glm::vec3(0, y, 0), half, half, half * 0.45f, r, EnvRoofGreen, 1.8f);
				y += half * 0.25f;
				half *= 0.78f;
			}

			m.Cylinder(base + glm::vec3(0, y + 2.0f, 0), { 0, 1, 0 }, 0.18f, 2.0f, 6, EnvRust, EnvRust);
		}

		void Container(FlatMesh& m, const glm::vec3& p, float yaw, int swatch)
		{
			const glm::mat3 r = RotY(yaw);
			m.Box(p + glm::vec3(0, 1.3f, 0), { 1.22f, 1.3f, 6.06f }, r, swatch);
			// Corrugation ribs.
			for (int i = -5; i <= 5; ++i)
			{
				m.Box(p + r * glm::vec3(1.25f, 1.3f, static_cast<float>(i) * 1.1f), { 0.03f, 1.2f, 0.12f }, r, swatch);
				m.Box(p + r * glm::vec3(-1.25f, 1.3f, static_cast<float>(i) * 1.1f), { 0.03f, 1.2f, 0.12f }, r, swatch);
			}
		}

		void Crane(FlatMesh& m, const glm::vec3& p, float yaw, float h)
		{
			const glm::mat3 r = RotY(yaw);

			for (const float sx : { -6.0f, 6.0f })
			{
				for (const float sz : { -5.0f, 5.0f })
				{
					m.Box(p + r * glm::vec3(sx, h * 0.5f, sz), { 0.5f, h * 0.5f, 0.5f }, r, EnvCraneYellow);
				}

				m.Box(p + r * glm::vec3(sx, h * 0.55f, 0), { 0.3f, 0.3f, 5.0f }, r, EnvCraneYellow);
			}

			// The boom reaching out over the water and the machinery house.
			m.Box(p + r * glm::vec3(0, h + 0.8f, -10.0f), { 7.0f, 0.8f, 26.0f }, r, EnvCraneYellow);
			m.Box(p + r * glm::vec3(0, h + 3.0f, 6.0f), { 3.5f, 1.8f, 3.5f }, r, EnvWhitePaint);
			m.Box(p + r * glm::vec3(0, h * 0.75f, 0), { 6.3f, 0.4f, 0.4f }, r, EnvCraneYellow);
			m.Box(p + r * glm::vec3(0, h + 1.8f, -34.0f), { 0.4f, 0.4f, 0.4f }, r, EnvBeacon);
		}

		void Tank(FlatMesh& m, const glm::vec3& p, float radius, float h, bool rusty)
		{
			const int sw = rusty ? EnvRust : EnvWhitePaint;
			m.Cylinder(p + glm::vec3(0, h * 0.5f, 0), { 0, 1, 0 }, radius, h * 0.5f, 14, sw, sw);
			m.Cone(p + glm::vec3(0, h, 0), { 0, 1, 0 }, radius, radius * 0.15f, radius * 0.18f, 14, rusty ? EnvRustDark : EnvMetal);

			// Bands of rust streaks and a stair rail.
			for (int i = 1; i < 4; ++i)
			{
				m.Cylinder(p + glm::vec3(0, h * static_cast<float>(i) / 4.0f, 0), { 0, 1, 0 }, radius + 0.05f, 0.12f, 14, EnvRustDark, EnvRustDark);
			}

			for (int k = 0; k < 8; ++k)
			{
				const float a = static_cast<float>(k) * 0.18f;
				const glm::vec3 out(std::cos(a), 0, std::sin(a));
				m.Box(p + out * (radius + 0.5f) + glm::vec3(0, h * (0.1f + 0.11f * static_cast<float>(k)), 0), { 0.5f, 0.06f, 0.5f }, RotY(-a), EnvMetalDark);
			}
		}

		void Pumpjack(FlatMesh& m, const glm::vec3& p, float yaw)
		{
			const glm::mat3 r = RotY(yaw);
			m.Box(p + glm::vec3(0, 0.25f, 0), { 1.2f, 0.25f, 3.5f }, r, EnvConcrete);
			// A-frame, walking beam, horse head and counterweight.
			for (const float s : { -0.7f, 0.7f })
			{
				m.Box(p + r * glm::vec3(s, 2.2f, 0.4f), { 0.12f, 2.0f, 0.12f }, r * glm::mat3(glm::rotate(glm::mat4(1.0f), 0.15f * s, glm::vec3(0, 0, 1))), EnvRedPaint);
			}

			const glm::mat3 tilt = r * glm::mat3(glm::rotate(glm::mat4(1.0f), 0.12f, glm::vec3(1, 0, 0)));
			m.Box(p + glm::vec3(0, 4.3f, 0) + r * glm::vec3(0, 0, 0.3f), { 0.2f, 0.25f, 3.2f }, tilt, EnvBlackPaint);
			m.Box(p + glm::vec3(0, 4.7f, 0) + r * glm::vec3(0, 0, -3.2f), { 0.35f, 0.9f, 0.4f }, tilt, EnvBlackPaint);
			m.Box(p + glm::vec3(0, 1.6f, 0) + r * glm::vec3(0, 0, 2.8f), { 0.6f, 0.8f, 0.5f }, r, EnvRust);
			m.Cylinder(p + r * glm::vec3(0, 1.0f, -3.4f), { 0, 1, 0 }, 0.12f, 1.0f, 6, EnvMetal, EnvMetal);
		}

		void FlareStack(PropSink& s, FlatMesh& m, const glm::vec3& p, float h)
		{
			m.Cylinder(p + glm::vec3(0, h * 0.5f, 0), { 0, 1, 0 }, 0.6f, h * 0.5f, 8, EnvRust, EnvRust);

			for (int i = 0; i < 3; ++i)
			{
				const float a = static_cast<float>(i) * 2.094f;
				const glm::vec3 foot = p + glm::vec3(std::cos(a), 0, std::sin(a)) * 4.0f;
				const glm::vec3 headPoint = p + glm::vec3(0, h * 0.7f, 0);
				m.Box((foot + headPoint) * 0.5f, { 0.08f, glm::length(headPoint - foot) * 0.5f, 0.08f }, Basis(glm::cross(headPoint - foot, glm::vec3(0, 0, 1)), headPoint - foot), EnvMetalDark);
			}

			m.Cone(p + glm::vec3(0, h, 0), { 0, 1, 0 }, 1.2f, 0.0f, 5.5f, 6, EnvFlame);
			s.Light(p + glm::vec3(0, h + 3.0f, 0), { 1.0f, 0.5f, 0.15f }, 4000.0f, 60.0f);
		}

		void PipeRack(FlatMesh& m, const glm::vec3& a, const glm::vec3& b)
		{
			const glm::vec3 along = b - a;
			const float len = glm::length(along);

			if (len < 1.0f)
			{
				return;
			}

			const glm::vec3 dir = along / len;
			const glm::vec3 side = glm::normalize(glm::cross(dir, glm::vec3(0, 1, 0)));
			const glm::mat3 rot = Basis(side, glm::vec3(0, 1, 0));

			for (float t = 0.0f; t <= len; t += 8.0f)
			{
				const glm::vec3 p = a + dir * t;
				m.Box(p + glm::vec3(0, 2.0f, 0), { 0.18f, 2.0f, 0.18f }, rot, EnvMetalDark);
				m.Box(p + glm::vec3(0, 3.9f, 0), { 0.15f, 0.12f, 1.4f }, Basis(dir, glm::vec3(0, 1, 0)), EnvMetalDark);
			}

			const int pipes[3] = { EnvRust, EnvWhitePaint, EnvRustDark };

			for (int i = 0; i < 3; ++i)
			{
				const glm::vec3 offset = side * (static_cast<float>(i) - 1.0f) * 0.8f + glm::vec3(0, 4.3f, 0);
				m.Cylinder((a + b) * 0.5f + offset, dir, 0.3f, len * 0.5f, 8, pipes[i], pipes[i]);
			}
		}

		void Billboard(FlatMesh& m, const glm::vec3& p, float yaw, int swatch, float height, bool lit)
		{
			const glm::mat3 r = RotY(yaw);

			for (const float s : { -3.2f, 3.2f })
			{
				m.Box(p + r * glm::vec3(s, height * 0.5f, 0), { 0.15f, height * 0.5f, 0.15f }, r, EnvMetalDark);
			}

			m.Box(p + r * glm::vec3(0, height + 1.8f, 0), { 5.0f, 1.9f, 0.2f }, r, EnvBlackPaint);
			m.Box(p + r * glm::vec3(0, height + 1.8f, -0.22f), { 4.8f, 1.7f, 0.02f }, r, swatch);
			m.Box(p + r * glm::vec3(0, height + 1.8f, 0.22f), { 4.8f, 1.7f, 0.02f }, r, swatch);
			// A big contrasting stripe so they read at speed.
			m.Box(p + r * glm::vec3(-1.4f, height + 2.2f, -0.25f), { 2.6f, 0.45f, 0.02f }, r, EnvWhitePaint);

			if (lit)
			{
				m.Box(p + r * glm::vec3(0, height - 0.15f, -0.9f), { 4.0f, 0.08f, 0.08f }, r, EnvLampHead);
			}
		}

		void TelephonePole(FlatMesh& m, const glm::vec3& p, float yaw)
		{
			const glm::mat3 r = RotY(yaw);
			m.Cylinder(p + glm::vec3(0, 4.5f, 0), { 0, 1, 0 }, 0.14f, 4.5f, 6, EnvWoodDark, EnvWoodDark);
			m.Box(p + glm::vec3(0, 8.4f, 0), { 0.08f, 0.08f, 1.0f }, r, EnvWoodDark);
		}

		void Chalet(PropSink& s, const glm::vec3& base, float yaw, bool snow)
		{
			FlatMesh& m = s.Flat(base);
			const glm::mat3 r = RotY(yaw);
			m.Box(base + glm::vec3(0, 1.2f, 0), { 5.2f, 1.2f, 4.2f }, r, EnvConcrete);
			m.Box(base + glm::vec3(0, 3.8f, 0), { 5.0f, 1.4f, 4.0f }, r, EnvWood);

			for (int i = -2; i <= 2; ++i)
			{
				m.Box(base + r * glm::vec3(static_cast<float>(i) * 1.8f, 3.9f, 4.02f), { 0.4f, 0.55f, 0.02f }, r, EnvWindowWarm);
			}

			// A steep gable roof.
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 a = base + r * glm::vec3(-6.0f, 5.2f, -5.0f);
			const glm::vec3 b = base + r * glm::vec3(6.0f, 5.2f, -5.0f);
			const glm::vec3 c = base + r * glm::vec3(6.0f, 5.2f, 5.0f);
			const glm::vec3 d = base + r * glm::vec3(-6.0f, 5.2f, 5.0f);
			const glm::vec3 ra = base + r * glm::vec3(-6.0f, 8.6f, 0.0f);
			const glm::vec3 rb = base + r * glm::vec3(6.0f, 8.6f, 0.0f);
			const int roof = snow ? EnvSnow : EnvRoofDark;
			const glm::vec3 n0 = r * glm::vec3(0, 1, -1);
			const glm::vec3 n1 = r * glm::vec3(0, 1, 1);
			m.Quad(a, b, rb, ra, roof, &n0);
			m.Quad(c, d, ra, rb, roof, &n1);
			const glm::vec3 e0 = r * glm::vec3(-1, 0, 0);
			const glm::vec3 e1 = r * glm::vec3(1, 0, 0);
			m.Tri(a, ra, d, EnvWood, &e0);
			m.Tri(b, c, rb, EnvWood, &e1);
			(void)up;
		}

		void Hut(FlatMesh& m, const glm::vec3& base, float yaw)
		{
			const glm::mat3 r = RotY(yaw);

			for (const float sx : { -1.6f, 1.6f })
			{
				for (const float sz : { -1.6f, 1.6f })
				{
					m.Box(base + r * glm::vec3(sx, 0.8f, sz), { 0.1f, 0.8f, 0.1f }, r, EnvWood);
				}
			}

			m.Box(base + glm::vec3(0, 2.4f, 0), { 1.8f, 0.8f, 1.8f }, r, EnvWood);
			m.Cone(base + glm::vec3(0, 3.2f, 0), { 0, 1, 0 }, 2.9f, 0.0f, 2.2f, 8, EnvThatch);
		}

		void Lantern(FlatMesh& m, const glm::vec3& p)
		{
			m.Lathe({ { 0.0f, -0.35f }, { 0.22f, -0.25f }, { 0.28f, 0.0f }, { 0.22f, 0.25f }, { 0.0f, 0.35f } }, 6, EnvLantern, p);
		}

		void Torii(FlatMesh& m, const glm::vec3& centre, const glm::vec3& right, float halfSpan, float height)
		{
			const glm::mat3 r = Basis(right, glm::vec3(0, 1, 0));

			for (const float s : { -1.0f, 1.0f })
			{
				const glm::vec3 base = centre + right * s * halfSpan;
				m.Cylinder(base + glm::vec3(0, height * 0.5f, 0), { 0, 1, 0 }, 0.55f, height * 0.5f, 8, EnvRedPaint, EnvRedPaint);
				m.Box(base + glm::vec3(0, 0.4f, 0), { 0.8f, 0.4f, 0.8f }, r, EnvBlackPaint);
			}

			m.Box(centre + glm::vec3(0, height * 0.82f, 0), { halfSpan + 0.6f, 0.35f, 0.4f }, r, EnvRedPaint);
			m.Box(centre + glm::vec3(0, height + 0.3f, 0), { halfSpan + 2.2f, 0.45f, 0.6f }, r, EnvBlackPaint);
			m.Box(centre + glm::vec3(0, height - 0.1f, 0), { halfSpan + 1.6f, 0.3f, 0.5f }, r, EnvRedPaint);
		}

		void Gantry(FlatMesh& m, const glm::vec3& centre, const glm::vec3& right, float halfSpan, float height, int signSwatch, bool checker)
		{
			const glm::mat3 r = Basis(right, glm::vec3(0, 1, 0));

			for (const float s : { -1.0f, 1.0f })
			{
				m.Box(centre + right * s * halfSpan + glm::vec3(0, height * 0.5f, 0), { 0.35f, height * 0.5f, 0.35f }, r, EnvMetal);
			}

			m.Box(centre + glm::vec3(0, height, 0), { halfSpan, 0.3f, 0.3f }, r, EnvMetal);
			m.Box(centre + glm::vec3(0, height + 1.2f, 0), { halfSpan, 0.25f, 0.25f }, r, EnvMetal);

			if (checker)
			{
				const int n = static_cast<int>(halfSpan * 2.0f / 0.8f);

				for (int i = 0; i < n; ++i)
				{
					for (int row = 0; row < 2; ++row)
					{
						const float x = -halfSpan + 0.4f + static_cast<float>(i) * 0.8f;
						const int sw = (i + row) % 2 == 0 ? EnvBlackPaint : EnvWhitePaint;
						m.Box(centre + right * x + glm::vec3(0, height + 0.4f + 0.8f * static_cast<float>(row), 0), { 0.4f, 0.4f, 0.05f }, r, sw);
					}
				}
			}
			else
			{
				for (const float x : { -halfSpan * 0.5f, halfSpan * 0.4f })
				{
					m.Box(centre + right * x + glm::vec3(0, height + 1.3f, 0.1f), { 3.0f, 1.3f, 0.08f }, r, signSwatch);
					m.Box(centre + right * x + glm::vec3(0, height + 1.6f, 0.0f), { 2.2f, 0.12f, 0.1f }, r, EnvWhitePaint);
					m.Box(centre + right * x + glm::vec3(0, height + 1.0f, 0.0f), { 1.4f, 0.12f, 0.1f }, r, EnvWhitePaint);
				}
			}
		}

		// A Burnout-style corner board: yellow plate, black arrows pointing the way the road turns.
		void Chevron(FlatMesh& m, const glm::vec3& p, const glm::vec3& facing, const glm::vec3& right, float turn)
		{
			const glm::vec3 up(0, 1, 0);
			const glm::mat3 r = Basis(right, up);
			m.Box(p + up * 0.6f, { 0.06f, 0.6f, 0.06f }, r, EnvMetalDark);
			m.Box(p + up * 1.55f, { 0.9f, 0.45f, 0.05f }, r, EnvChevronYellow);

			for (int k = -1; k <= 1; ++k)
			{
				const glm::vec3 c = p + up * 1.55f + right * (static_cast<float>(k) * 0.55f) + facing * 0.06f;
				const glm::vec3 tip = c + right * turn * 0.22f;
				const glm::vec3 a = c - right * turn * 0.12f + up * 0.35f;
				const glm::vec3 b = c - right * turn * 0.12f - up * 0.35f;
				const glm::vec3 inner = c + right * turn * 0.02f;
				m.Tri(a, tip, inner, EnvBlackPaint, &facing);
				m.Tri(inner, tip, b, EnvBlackPaint, &facing);
			}
		}

		void StoneWall(FlatMesh& m, const glm::vec3& a, const glm::vec3& b)
		{
			const glm::vec3 along = b - a;
			const float len = glm::length(along);

			if (len < 0.5f)
			{
				return;
			}

			m.Box((a + b) * 0.5f + glm::vec3(0, 0.5f, 0), { 0.3f, 0.6f, len * 0.5f }, Basis(glm::cross(glm::vec3(0, 1, 0), along), glm::vec3(0, 1, 0)), EnvRock);
		}

	} // namespace

	void PropLamp(FlatMesh& m, const glm::vec3& base, float yaw, float height, int headSwatch)
	{
		const glm::mat3 r = RotY(yaw);
		m.Cylinder(base + glm::vec3(0, height * 0.5f, 0), { 0, 1, 0 }, 0.12f, height * 0.5f, 6, EnvMetalDark, EnvMetalDark);
		m.Box(base + r * glm::vec3(0, height, -1.0f), { 0.07f, 0.07f, 1.0f }, r, EnvMetalDark);
		m.Box(base + r * glm::vec3(0, height - 0.1f, -1.9f), { 0.25f, 0.1f, 0.45f }, r, EnvMetalDark);
		m.Box(base + r * glm::vec3(0, height - 0.22f, -1.9f), { 0.2f, 0.03f, 0.38f }, r, headSwatch);
	}

	EnvLook EnvSwatchLook(int swatch, const TrackTheme& theme)
	{
		const Scenery k = theme.Kind;
		const glm::vec3 accent = theme.Accent;
		const bool wet = theme.Rain > 0.3f;
		const float rough = wet ? 0.35f : 0.75f;

		switch (swatch)
		{
		case EnvTrunk:
			return { k == Scenery::Tropical ? glm::vec3(0.45f, 0.36f, 0.24f) : glm::vec3(0.26f, 0.17f, 0.1f), 0.9f, 0.0f, {} };
		case EnvLeaf:
			if (k == Scenery::Italian)
				return { { 0.32f, 0.4f, 0.16f }, 0.8f, 0.0f, {} };
			if (k == Scenery::Tropical)
				return { { 0.16f, 0.55f, 0.12f }, 0.7f, 0.0f, {} };
			return { { 0.16f, 0.38f, 0.1f }, 0.8f, 0.0f, {} };
		case EnvLeafDark:
			return { k == Scenery::Alpine ? glm::vec3(0.06f, 0.18f, 0.1f) : glm::vec3(0.08f, 0.24f, 0.08f), 0.85f, 0.0f, {} };
		case EnvLeafLight:
			return { { 0.45f, 0.62f, 0.18f }, 0.8f, 0.0f, {} };
		case EnvPalmLeaf:
			return { { 0.22f, 0.6f, 0.14f }, 0.6f, 0.0f, {} };
		case EnvBlossom:
			return { { 1.0f, 0.62f, 0.75f }, 0.7f, 0.0f, { 0.04f, 0.02f, 0.03f } };
		case EnvCactus:
			return { { 0.25f, 0.45f, 0.2f }, 0.7f, 0.0f, {} };
		case EnvRock:
			if (k == Scenery::Canyon)
				return { { 0.7f, 0.38f, 0.2f }, 0.9f, 0.0f, {} };
			if (k == Scenery::Italian)
				return { { 0.78f, 0.72f, 0.6f }, 0.85f, 0.0f, {} };
			return { { 0.5f, 0.49f, 0.47f }, 0.9f, 0.0f, {} };
		case EnvRockDark:
			return { k == Scenery::Canyon ? glm::vec3(0.45f, 0.22f, 0.12f) : glm::vec3(0.3f, 0.3f, 0.3f), 0.9f, 0.0f, {} };
		case EnvSnow:
			return { { 0.92f, 0.95f, 1.0f }, 0.5f, 0.0f, {} };
		case EnvSand:
			return { { 0.88f, 0.78f, 0.56f }, 0.9f, 0.0f, {} };
		case EnvRoofTerracotta:
			return { { 0.72f, 0.3f, 0.14f }, 0.7f, 0.0f, {} };
		case EnvRoofDark:
			return { { 0.16f, 0.16f, 0.18f }, rough, 0.2f, {} };
		case EnvRoofGreen:
			return { k == Scenery::Eastern ? glm::vec3(0.12f, 0.28f, 0.24f) : glm::vec3(0.2f, 0.4f, 0.3f), 0.5f, 0.3f, {} };
		case EnvStucco:
			return { { 0.9f, 0.82f, 0.64f }, 0.85f, 0.0f, {} };
		case EnvWood:
			return { { 0.45f, 0.28f, 0.14f }, 0.8f, 0.0f, {} };
		case EnvWoodDark:
			return { { 0.22f, 0.14f, 0.08f }, 0.85f, 0.0f, {} };
		case EnvMetal:
			return { { 0.62f, 0.64f, 0.66f }, 0.35f, 0.9f, {} };
		case EnvMetalDark:
			return { { 0.2f, 0.21f, 0.22f }, 0.45f, 0.8f, {} };
		case EnvRust:
			return { { 0.5f, 0.24f, 0.1f }, 0.85f, 0.4f, {} };
		case EnvRustDark:
			return { { 0.28f, 0.13f, 0.07f }, 0.9f, 0.4f, {} };
		case EnvConcrete:
			return { { 0.58f, 0.57f, 0.54f }, rough, 0.0f, {} };
		case EnvConcreteDark:
			return { { 0.32f, 0.32f, 0.31f }, rough, 0.0f, {} };
		case EnvContainer0:
			return { { 0.7f, 0.12f, 0.08f }, 0.6f, 0.3f, {} };
		case EnvContainer1:
			return { { 0.08f, 0.28f, 0.6f }, 0.6f, 0.3f, {} };
		case EnvContainer2:
			return { { 0.1f, 0.45f, 0.2f }, 0.6f, 0.3f, {} };
		case EnvContainer3:
			return { { 0.85f, 0.55f, 0.08f }, 0.6f, 0.3f, {} };
		case EnvContainer4:
			return { { 0.55f, 0.55f, 0.55f }, 0.6f, 0.3f, {} };
		case EnvCraneYellow:
			return { { 0.95f, 0.7f, 0.05f }, 0.5f, 0.2f, {} };
		case EnvRedPaint:
			return { k == Scenery::Eastern ? glm::vec3(0.75f, 0.08f, 0.05f) : glm::vec3(0.7f, 0.1f, 0.08f), 0.5f, 0.0f, {} };
		case EnvWhitePaint:
			return { { 0.88f, 0.88f, 0.86f }, 0.5f, 0.0f, {} };
		case EnvBlackPaint:
			return { { 0.03f, 0.03f, 0.035f }, 0.5f, 0.0f, {} };
		case EnvGlassDark:
			return { { 0.05f, 0.08f, 0.12f }, 0.05f, 0.0f, {} };
		case EnvSignGreen:
			return { { 0.02f, 0.38f, 0.16f }, 0.5f, 0.0f, { 0.0f, 0.03f, 0.01f } };
		case EnvSignBlue:
			return { { 0.04f, 0.18f, 0.6f }, 0.5f, 0.0f, { 0.0f, 0.01f, 0.04f } };
		case EnvBillboard0:
			return { accent, 0.5f, 0.0f, theme.Night ? accent * 0.6f : glm::vec3(0.0f) };
		case EnvBillboard1:
			return { { 0.95f, 0.85f, 0.1f }, 0.5f, 0.0f, theme.Night ? glm::vec3(0.5f, 0.45f, 0.05f) : glm::vec3(0.0f) };
		case EnvBillboard2:
			return { { 0.1f, 0.55f, 0.95f }, 0.5f, 0.0f, theme.Night ? glm::vec3(0.05f, 0.3f, 0.6f) : glm::vec3(0.0f) };
		case EnvBillboard3:
			return { { 0.95f, 0.25f, 0.1f }, 0.5f, 0.0f, theme.Night ? glm::vec3(0.6f, 0.12f, 0.04f) : glm::vec3(0.0f) };
		case EnvChevronYellow:
			return { { 1.0f, 0.82f, 0.05f }, 0.4f, 0.0f, { 0.15f, 0.12f, 0.0f } };
		case EnvAccent:
			return { accent, 0.5f, 0.0f, {} };
		case EnvThatch:
			return { { 0.62f, 0.5f, 0.28f }, 0.95f, 0.0f, {} };
		case EnvVine:
			return { { 0.24f, 0.4f, 0.12f }, 0.8f, 0.0f, {} };
		case EnvWater:
			return { { 0.05f, 0.25f, 0.35f }, 0.05f, 0.0f, {} };
		case EnvTire:
			return { { 0.05f, 0.05f, 0.05f }, 0.9f, 0.0f, {} };
		case EnvLampHead:
			return { { 1.0f, 0.97f, 0.9f }, 0.3f, 0.0f, theme.Night ? glm::vec3(1.0f, 0.95f, 0.85f) : glm::vec3(0.15f) };
		case EnvSodium:
			return { { 1.0f, 0.7f, 0.3f }, 0.3f, 0.0f, theme.Night ? glm::vec3(1.0f, 0.55f, 0.15f) : glm::vec3(0.12f, 0.07f, 0.02f) };
		case EnvLantern:
			return { { 1.0f, 0.2f, 0.1f }, 0.4f, 0.0f, theme.Night ? glm::vec3(1.0f, 0.22f, 0.08f) : glm::vec3(0.25f, 0.04f, 0.02f) };
		case EnvNeonPink:
			return { { 1.0f, 0.2f, 0.7f }, 0.3f, 0.0f, theme.Night ? glm::vec3(1.0f, 0.15f, 0.65f) : glm::vec3(0.3f, 0.05f, 0.2f) };
		case EnvNeonCyan:
			return { { 0.2f, 0.9f, 1.0f }, 0.3f, 0.0f, theme.Night ? glm::vec3(0.1f, 0.8f, 1.0f) : glm::vec3(0.03f, 0.25f, 0.3f) };
		case EnvNeonYellow:
			return { { 1.0f, 0.9f, 0.2f }, 0.3f, 0.0f, theme.Night ? glm::vec3(1.0f, 0.85f, 0.15f) : glm::vec3(0.3f, 0.25f, 0.04f) };
		case EnvFlame:
			return { { 1.0f, 0.55f, 0.1f }, 0.5f, 0.0f, { 1.0f, 0.45f, 0.08f } };
		case EnvWindowWarm:
			return { { 0.9f, 0.7f, 0.4f }, 0.2f, 0.0f, theme.Night ? glm::vec3(0.9f, 0.6f, 0.25f) : glm::vec3(0.0f) };
		case EnvSignLight:
			return { { 1.0f, 1.0f, 1.0f }, 0.3f, 0.0f, { 0.8f, 0.8f, 0.8f } };
		case EnvBeacon:
			return { { 1.0f, 0.1f, 0.05f }, 0.3f, 0.0f, { 1.0f, 0.08f, 0.04f } };
		default:
			return { { 0.5f, 0.5f, 0.5f }, 0.7f, 0.0f, {} };
		}
	}

	namespace
	{

		Grain EnvGrain(int swatch)
		{
			switch (swatch)
			{
			case EnvTrunk:
				return Grain::Bark;
			case EnvLeaf:
			case EnvLeafDark:
			case EnvLeafLight:
			case EnvPalmLeaf:
			case EnvBlossom:
			case EnvCactus:
			case EnvVine:
				return Grain::Leaves;
			case EnvRock:
			case EnvRockDark:
				return Grain::Rock;
			case EnvSnow:
				return Grain::Snow;
			case EnvSand:
				return Grain::Sand;
			case EnvRoofTerracotta:
			case EnvRoofGreen:
				return Grain::Tiles;
			case EnvRoofDark:
			case EnvConcrete:
			case EnvConcreteDark:
			case EnvStucco:
				return Grain::Concrete;
			case EnvWood:
			case EnvWoodDark:
				return Grain::Wood;
			case EnvMetal:
			case EnvMetalDark:
			case EnvCraneYellow:
			case EnvContainer0:
			case EnvContainer1:
			case EnvContainer2:
			case EnvContainer3:
			case EnvContainer4:
				return Grain::Metal;
			case EnvRust:
			case EnvRustDark:
				return Grain::Rust;
			case EnvRedPaint:
			case EnvWhitePaint:
			case EnvBlackPaint:
			case EnvSignGreen:
			case EnvSignBlue:
			case EnvBillboard0:
			case EnvBillboard1:
			case EnvBillboard2:
			case EnvBillboard3:
			case EnvChevronYellow:
			case EnvAccent:
				return Grain::Paint;
			case EnvGlassDark:
				return Grain::Glass;
			case EnvThatch:
				return Grain::Thatch;
			case EnvTire:
				return Grain::Rubber;
			default:
				return swatch >= EnvLampHead ? Grain::Emissive : Grain::Plain;
			}
		}

	} // namespace

	PaletteImages MakeEnvPalette(const TrackTheme& theme)
	{
		std::vector<SwatchPaint> swatches(static_cast<std::size_t>(PaletteGrid * PaletteGrid));

		for (int s = 0; s < PaletteGrid * PaletteGrid; ++s)
		{
			const EnvLook look = EnvSwatchLook(s, theme);
			auto& p = swatches[static_cast<std::size_t>(s)];
			p.Color = look.Color;
			p.Roughness = look.Roughness;
			p.Metallic = look.Metallic;
			p.Emissive = look.Emissive;
			p.Pattern = EnvGrain(s);

			// Containers and painted metal rust through.
			if (s >= EnvContainer0 && s <= EnvContainer4)
			{
				p.Roughness = 0.65f;
			}
		}

		// Industrial and rain-soaked places are the dirtiest.
		float dirt = 0.85f; // Grimy: weathered, sooty, sun-baked.

		if (theme.Kind == Scenery::Refinery || theme.Kind == Scenery::Harbor)
		{
			dirt = 0.95f;
		}
		else if (theme.Kind == Scenery::Alpine || theme.Kind == Scenery::Tropical)
		{
			dirt = 0.7f;
		}

		return MakePaletteImages(EnvPaletteResolution, swatches, dirt, theme.Seed * 13u + 7u);
	}

	namespace
	{

		struct Placer
		{
			const Track& T;
			PropSink& S;
			Rng R;
			PropCounts Counts;

			// A point `offset` metres beyond the road edge on `side` at a sample, on the ground.
			glm::vec3 Beside(const TrackSample& s, float side, float offset) const
			{
				glm::vec3 p = s.Position + glm::normalize(glm::vec3(s.Right.x, 0.0f, s.Right.z)) * side * (s.HalfWidth + offset);
				p.y = S.Ground(p.x, p.z);
				return p;
			}

			bool Clear(const glm::vec3& p, float radius) const { return S.Clear(p, radius); }

			// Buildings already placed (x, z, radius): rows on the inside of a bend crowd together,
			// and the outer rows must not sink into the inner ones.
			std::vector<glm::vec3> Taken;

			bool Free(const glm::vec3& p, float radius) const
			{
				for (const glm::vec3& t : Taken)
				{
					const float dx = p.x - t.x;
					const float dz = p.z - t.y;
					const float r = radius + t.z;

					if (dx * dx + dz * dz < r * r)
					{
						return false;
					}
				}

				return true;
			}

			void Take(const glm::vec3& p, float radius) { Taken.push_back({ p.x, p.z, radius }); }
		};

		void Buildings(Placer& P, const TrackPath& path, float side, float setback, float minH, float maxH, const int* styles, int styleCount,
			Roof roof, int roofSwatch, float density)
		{
			float next = P.R.Range(0.0f, 20.0f);

			while (next < path.Length - 10.0f)
			{
				const int index = std::clamp(static_cast<int>(next / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
				const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];
				const float w = P.R.Range(12.0f, 26.0f);
				const float d = P.R.Range(12.0f, 22.0f);

				if ((s.Flags & TrackTunnel) == 0 && P.R.Chance(density))
				{
					const float h = P.R.Range(minH, maxH) * (P.R.Chance(0.15f) ? 1.6f : 1.0f);
					const glm::vec3 p = P.Beside(s, side, setback + d * 0.5f);
					const float radius = std::sqrt(w * w + d * d) * 0.5f;

					if (P.Clear(p, radius + 2.0f) && P.Free(p, radius * 0.8f))
					{
						P.Take(p, radius * 0.8f);
						const int style = styles[P.R.Int(0, styleCount - 1)];
						Building(P.S, p, YawOf(s.Forward), w, d, h, style, roof, roofSwatch);
						++P.Counts.Props;

						// Neon signs on night shophouses.
						if (style == 3 && P.R.Chance(0.6f))
						{
							FlatMesh& m = P.S.Flat(p);
							const glm::mat3 r = RotY(YawOf(s.Forward));
							const int neon = EnvNeonPink + P.R.Int(0, 2);
							const glm::vec3 face = p - glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side * (d * 0.5f + 0.4f);
							m.Box(face + glm::vec3(0, h * 0.55f, 0) + r * glm::vec3(P.R.Range(-w * 0.3f, w * 0.3f), 0, 0), { 0.35f, h * 0.25f, 0.6f }, r, neon);
						}
					}
				}

				next += w + P.R.Range(2.0f, 8.0f);
			}
		}

		// Calls `place` about every `spacing` metres along the path on both sides.
		template <typename F> void Along(Placer& P, const TrackPath& path, float spacing, float jitter, F&& place)
		{
			for (const float side : { -1.0f, 1.0f })
			{
				float next = P.R.Range(0.0f, spacing);

				while (next < path.Length - 2.0f)
				{
					const int index = std::clamp(static_cast<int>(next / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
					place(path.Samples[static_cast<std::size_t>(index)], side);
					next += spacing * (1.0f + P.R.Range(-jitter, jitter));
				}
			}
		}

		void Trees(Placer& P, const TrackPath& path, float spacing, float near, float far, const std::function<void(FlatMesh&, const glm::vec3&, float)>& tree,
			float minH, float maxH)
		{
			Along(P, path, spacing, 0.6f,
				[&](const TrackSample& s, float side)
				{
					if (s.Flags & TrackTunnel)
					{
						return;
					}

					const glm::vec3 p = P.Beside(s, side, P.R.Range(near, far));

					if (P.Clear(p, 3.0f))
					{
						tree(P.S.Flat(p), p, P.R.Range(minH, maxH));
						++P.Counts.Props;
					}
				});
		}

		void Lamps(Placer& P, const TrackPath& path, float spacing, int head, const glm::vec3& color, bool lights, bool bothSides)
		{
			int k = 0;

			for (float d = P.R.Range(0.0f, spacing); d < path.Length; d += spacing)
			{
				const int index = std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
				const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];
				const float side = bothSides ? ((k++ % 2) ? 1.0f : -1.0f) : 1.0f;

				if (s.Flags & (TrackTunnel | (side > 0 ? TrackNoWallRight : TrackNoWallLeft)))
				{
					continue;
				}

				const glm::vec3 p = P.Beside(s, side, 1.6f);

				if (!P.Clear(p, 0.5f))
				{
					continue;
				}

				const glm::vec3 inward = -glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side;
				PropLamp(P.S.Flat(p), p, YawOf(inward), 9.0f, head);
				++P.Counts.Props;

				if (lights && P.S.Light(p + inward * 1.9f + glm::vec3(0, 8.4f, 0), color, 900.0f, 26.0f))
				{
					++P.Counts.Lights;
				}
			}
		}

	} // namespace

	PropCounts ScatterProps(const Track& track, PropSink& sink, std::uint32_t seed)
	{
		Placer P{ track, sink, Rng(seed), {} };
		const TrackTheme& theme = track.GetTheme();
		const bool night = theme.Night;

		for (int pi = 0; pi < track.GetPathCount(); ++pi)
		{
			const TrackPath& path = track.GetPath(pi);
			const bool branch = pi > 0;

			switch (theme.Kind)
			{
			case Scenery::City:
			{
				const int styles[] = { 0, 0, 0, 1, 2 };
				for (const float side : { -1.0f, 1.0f })
				{
					Buildings(P, path, side, 9.0f, 22.0f, 70.0f, styles, 5, Roof::Flat, EnvRoofDark, 0.95f);
					Buildings(P, path, side, 36.0f, 40.0f, 110.0f, styles, 3, Roof::Flat, EnvRoofDark, 0.85f);
					Buildings(P, path, side, 66.0f, 50.0f, 150.0f, styles, 3, Roof::Flat, EnvRoofDark, 0.75f);
					Buildings(P, path, side, 100.0f, 60.0f, 180.0f, styles, 3, Roof::Flat, EnvRoofDark, 0.55f);
				}
				Lamps(P, path, 32.0f, EnvLampHead, { 1.0f, 0.9f, 0.75f }, night, true);
				Trees(P, path, 30.0f, 3.5f, 5.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvLeaf, 0.8f); }, 5.0f, 7.0f);
				break;
			}
			case Scenery::Harbor:
			{
				const int styles[] = { 1, 1, 2 };
				for (const float side : { -1.0f, 1.0f })
				{
					Buildings(P, path, side, 14.0f, 9.0f, 16.0f, styles, 3, Roof::Flat, EnvRoofDark, 0.95f);
					Buildings(P, path, side, 42.0f, 12.0f, 30.0f, styles, 3, Roof::Flat, EnvRoofDark, 0.8f); // Warehouses behind.
					Buildings(P, path, side, 72.0f, 14.0f, 36.0f, styles, 3, Roof::Flat, EnvRoofDark, 0.55f);
				}
				Along(P, path, 15.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(6.0f, 30.0f));

						if (!P.Clear(p, 8.0f))
						{
							return;
						}

						FlatMesh& m = P.S.Flat(p);
						const float yaw = YawOf(s.Forward) + (P.R.Chance(0.3f) ? glm::half_pi<float>() : 0.0f);
						const int stack = P.R.Int(1, 4);

						for (int k = 0; k < stack; ++k)
						{
							Container(m, p + glm::vec3(0, 2.6f * static_cast<float>(k), 0), yaw + P.R.Range(-0.05f, 0.05f), EnvContainer0 + P.R.Int(0, 4));
						}

						++P.Counts.Props;
					});
				if (!branch)
				{
					Along(P, path, 260.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 40.0f);

							if (P.Clear(p, 16.0f))
							{
								Crane(P.S.Flat(p), p, YawOf(glm::vec3(s.Right.x, 0, s.Right.z) * side), 28.0f);
								++P.Counts.Props;
							}
						});
				}
				Lamps(P, path, 34.0f, EnvSodium, { 1.0f, 0.62f, 0.25f }, true, true);
				break;
			}
			case Scenery::Canyon:
			{
				Along(P, path, 50.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const float off = P.R.Range(40.0f, 180.0f);
						const glm::vec3 p = P.Beside(s, side, off);
						const float radius = P.R.Range(12.0f, 30.0f);

						if (!P.Clear(p, radius + 4.0f))
						{
							return;
						}

						// Mesa: a rock-textured prism with a ledge.
						UvMesh& u = P.S.Rock(p);
						const float h = P.R.Range(25.0f, 70.0f);
						const int sides = 7;
						const float tile = 24.0f;

						for (int tier = 0; tier < 2; ++tier)
						{
							const float r0 = radius * (tier == 0 ? 1.0f : 0.7f);
							const float y0 = tier == 0 ? -2.0f : h * 0.55f;
							const float y1 = tier == 0 ? h * 0.55f : h;

							for (int k = 0; k < sides; ++k)
							{
								const float a0 = glm::two_pi<float>() * static_cast<float>(k) / sides;
								const float a1 = glm::two_pi<float>() * static_cast<float>(k + 1) / sides;
								const glm::vec3 c0 = p + glm::vec3(std::cos(a0) * r0, y0, std::sin(a0) * r0);
								const glm::vec3 c1 = p + glm::vec3(std::cos(a1) * r0, y0, std::sin(a1) * r0);
								const glm::vec3 c2 = p + glm::vec3(std::cos(a1) * r0 * 0.92f, y1, std::sin(a1) * r0 * 0.92f);
								const glm::vec3 c3 = p + glm::vec3(std::cos(a0) * r0 * 0.92f, y1, std::sin(a0) * r0 * 0.92f);
								const float u0 = static_cast<float>(k) * r0 / tile;
								const float u1 = static_cast<float>(k + 1) * r0 / tile;
								// Counter-clockwise seen from outside: angles grow toward +Z, so go c1 -> c0.
								u.Quad(c1, c0, c3, c2, { u1, (y0) / -tile }, { u0, (y0) / -tile }, { u0, y1 / -tile }, { u1, y1 / -tile }, (c0 + c1) * 0.5f - glm::vec3(p.x, (c0.y + c1.y) * 0.5f, p.z));
								// The flat top.
								const glm::vec3 top = p + glm::vec3(0, y1, 0);
								u.Tri({ top, { 0, 1, 0 }, { 0.5f, 0.5f } }, { c2, { 0, 1, 0 }, { 0.0f, 0.0f } }, { c3, { 0, 1, 0 }, { 1.0f, 0.0f } });
							}
						}

						++P.Counts.Props;
					});
				Trees(P, path, 12.0f, 4.0f, 45.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Cactus(m, p, h, P.R.Range(0.0f, 6.0f)); }, 3.0f, 6.0f);
				Along(P, path, 16.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(4.0f, 25.0f));

						if (P.Clear(p, 3.0f))
						{
							Rock(P.S.Flat(p), p, P.R.Range(1.0f, 3.5f), P.R, EnvRock);
							++P.Counts.Props;
						}
					});
				if (!branch)
				{
					Along(P, path, 45.0f, 0.1f,
						[&](const TrackSample& s, float side)
						{
							if (side > 0.0f)
							{
								const glm::vec3 p = P.Beside(s, side, 5.0f);

								if (P.Clear(p, 1.0f))
								{
									TelephonePole(P.S.Flat(p), p, YawOf(s.Forward));
								}
							}
						});
					Along(P, path, 280.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 10.0f);

							if (P.Clear(p, 6.0f))
							{
								Billboard(P.S.Flat(p), p, YawOf(-glm::vec3(s.Right.x, 0, s.Right.z) * side) + glm::half_pi<float>() * 0.5f * side,
									EnvBillboard0 + P.R.Int(0, 3), 5.0f, false);
							}
						});
				}
				break;
			}
			case Scenery::Alpine:
			{
				Trees(P, path, 6.0f, 4.0f, 70.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Pine(m, p, h, P.R.Chance(0.7f), EnvLeafDark); }, 8.0f, 18.0f);
				Trees(P, path, 9.0f, 70.0f, 160.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Pine(m, p, h, P.R.Chance(0.8f), EnvLeafDark); }, 10.0f, 22.0f);
				Along(P, path, 20.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(4.0f, 40.0f));

						if (P.Clear(p, 4.0f))
						{
							Rock(P.S.Flat(p), p, P.R.Range(1.5f, 5.0f), P.R, EnvRock);
							++P.Counts.Props;
						}
					});
				Along(P, path, 170.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(16.0f, 60.0f));

						if (P.Clear(p, 9.0f))
						{
							Chalet(P.S, p, YawOf(s.Forward), true);
							P.S.Light(p + glm::vec3(0, 3.0f, 0), { 1.0f, 0.7f, 0.4f }, 300.0f, 14.0f);
							++P.Counts.Props;
						}
					});
				break;
			}
			case Scenery::Eastern:
			{
				const int styles[] = { 3, 3, 3, 1 };
				for (const float side : { -1.0f, 1.0f })
				{
					Buildings(P, path, side, 7.0f, 8.0f, 16.0f, styles, 4, Roof::Pagoda, EnvRoofGreen, 1.0f);
					Buildings(P, path, side, 30.0f, 14.0f, 40.0f, styles, 4, Roof::Flat, EnvRoofDark, 0.8f);
					Buildings(P, path, side, 58.0f, 20.0f, 60.0f, styles, 4, Roof::Flat, EnvRoofDark, 0.65f);
					Buildings(P, path, side, 90.0f, 30.0f, 90.0f, styles, 4, Roof::Flat, EnvRoofDark, 0.45f);
				}
				// Lantern strings across the road and torii gates.
				int k = 0;
				for (float d = 20.0f; d < path.Length - 10.0f; d += 36.0f, ++k)
				{
					const int index = std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
					const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];

					if (s.Flags & TrackTunnel)
					{
						continue;
					}

					const glm::vec3 right = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z));
					const float span = s.HalfWidth + 3.0f;

					if (!branch && k % 9 == 4)
					{
						Torii(P.S.Flat(s.Position), s.Position, right, span, 10.0f);
						++P.Counts.Props;
						continue;
					}

					// A string needs a post at each end: not where a junction opens the roadside
					// (the post would stand in the other road).
					if (s.Flags & (TrackNoWallLeft | TrackNoWallRight))
					{
						continue;
					}

					FlatMesh& m = P.S.Flat(s.Position);
					const int count = 9;
					const float ropeTop = 8.9f;
					const auto rope = [&](float t)
					{
						const float sag = 1.2f * (1.0f - (2.0f * t - 1.0f) * (2.0f * t - 1.0f));
						return s.Position + right * glm::mix(-span, span, t) + glm::vec3(0, ropeTop - sag, 0);
					};

					// Lacquered posts with a cross arm, and the rope sagging between them.
					for (const float side : { -1.0f, 1.0f })
					{
						const glm::vec3 base = s.Position + right * side * span + glm::vec3(0, -0.6f, 0);
						const float height = ropeTop + 0.6f + 0.5f;
						m.Cylinder(base + glm::vec3(0, height * 0.5f, 0), { 0, 1, 0 }, 0.16f, height * 0.5f, 6, EnvRedPaint, EnvWoodDark);
						m.Box(base + glm::vec3(0, height - 0.15f, 0), { 0.7f, 0.1f, 0.12f }, glm::mat3(glm::vec3(right.x, 0, right.z), glm::vec3(0, 1, 0),
							glm::vec3(-right.z, 0, right.x)), EnvWoodDark);
					}

					constexpr int ropeSegments = 16;

					for (int i = 0; i < ropeSegments; ++i)
					{
						const glm::vec3 a0 = rope(static_cast<float>(i) / ropeSegments);
						const glm::vec3 a1 = rope(static_cast<float>(i + 1) / ropeSegments);
						const glm::vec3 d = a1 - a0;
						m.Cylinder((a0 + a1) * 0.5f, glm::normalize(d), 0.035f, glm::length(d) * 0.5f, 4, EnvWoodDark, EnvWoodDark);
					}

					// Each lantern hangs from the rope on a short cord.
					for (int i = 1; i < count - 1; ++i)
					{
						const glm::vec3 hook = rope(static_cast<float>(i) / (count - 1));
						m.Cylinder(hook + glm::vec3(0, -0.25f, 0), { 0, 1, 0 }, 0.02f, 0.25f, 4, EnvBlackPaint, EnvBlackPaint);
						Lantern(m, hook + glm::vec3(0, -0.85f, 0));
					}

					if (k % 3 == 0 && P.S.Light(s.Position + glm::vec3(0, 7.0f, 0), { 1.0f, 0.3f, 0.12f }, 700.0f, 22.0f))
					{
						++P.Counts.Lights;
					}
				}
				Trees(P, path, 55.0f, 4.0f, 7.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvBlossom, 1.1f); }, 5.0f, 7.0f);
				if (!branch)
				{
					Along(P, path, 420.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 40.0f);

							if (P.Clear(p, 14.0f))
							{
								Pagoda(P.S, p, YawOf(s.Forward), 7.0f, 5);
								++P.Counts.Props;
							}
						});
				}
				break;
			}
			case Scenery::Tropical:
			{
				const int styles[] = { 2 };
				Trees(P, path, 8.0f, 3.5f, 40.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Palm(m, p, h, P.R.Range(0.05f, 0.3f), P.R.Range(0.0f, 6.28f)); }, 8.0f, 14.0f);
				Along(P, path, 38.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(10.0f, 30.0f));

						if (P.Clear(p, 4.0f))
						{
							Hut(P.S.Flat(p), p, P.R.Range(0.0f, 6.0f));
							++P.Counts.Props;
						}
					});
				for (const float side : { -1.0f, 1.0f })
				{
					Buildings(P, path, side, 30.0f, 12.0f, 28.0f, styles, 1, Roof::Hip, EnvRoofTerracotta, 0.8f);
					Buildings(P, path, side, 62.0f, 14.0f, 36.0f, styles, 1, Roof::Hip, EnvRoofTerracotta, 0.6f);
					Buildings(P, path, side, 94.0f, 18.0f, 48.0f, styles, 1, Roof::Hip, EnvRoofTerracotta, 0.4f);
				}
				Trees(P, path, 18.0f, 3.0f, 12.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Bush(m, p, h, P.R.Chance(0.3f) ? EnvBlossom : EnvLeaf); }, 1.0f, 1.8f);
				break;
			}
			case Scenery::Refinery:
			{
				Along(P, path, 38.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const float radius = P.R.Range(7.0f, 14.0f);
						const glm::vec3 p = P.Beside(s, side, P.R.Range(10.0f, 60.0f) + radius);

						if (P.Clear(p, radius + 2.0f))
						{
							Tank(P.S.Flat(p), p, radius, P.R.Range(9.0f, 18.0f), P.R.Chance(0.75f));
							++P.Counts.Props;
						}
					});
				Along(P, path, 28.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(8.0f, 70.0f));

						if (P.Clear(p, 5.0f))
						{
							Pumpjack(P.S.Flat(p), p, P.R.Range(0.0f, 6.0f));
							++P.Counts.Props;
						}
					});
				if (!branch)
				{
					Along(P, path, 300.0f, 0.4f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, P.R.Range(30.0f, 60.0f));

							if (P.Clear(p, 5.0f))
							{
								FlareStack(P.S, P.S.Flat(p), p, P.R.Range(30.0f, 45.0f));
								++P.Counts.Props;
								++P.Counts.Lights;
							}
						});
					// Pipe racks along the road.
					for (const float side : { -1.0f, 1.0f })
					{
						for (float d = 0.0f; d + 60.0f < path.Length; d += 180.0f)
						{
							const auto& a = path.Samples[static_cast<std::size_t>(std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1))];
							const auto& b = path.Samples[static_cast<std::size_t>(std::clamp(static_cast<int>((d + 60.0f) / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1))];
							const glm::vec3 pa = P.Beside(a, side, 6.0f);
							const glm::vec3 pb = P.Beside(b, side, 6.0f);

							if (std::abs(a.Curvature) < 0.004f && P.Clear(pa, 2.0f) && P.Clear(pb, 2.0f) && P.Clear((pa + pb) * 0.5f, 2.0f))
							{
								PipeRack(P.S.Flat(pa), pa, pb);
								++P.Counts.Props;
							}
						}
					}
				}
				{
					const int styles[] = { 1 };
					for (const float side : { -1.0f, 1.0f })
					{
						Buildings(P, path, side, 12.0f, 8.0f, 14.0f, styles, 1, Roof::Flat, EnvRustDark, 0.85f);
						Buildings(P, path, side, 40.0f, 10.0f, 22.0f, styles, 1, Roof::Flat, EnvRustDark, 0.7f);
						Buildings(P, path, side, 75.0f, 12.0f, 28.0f, styles, 1, Roof::Flat, EnvRustDark, 0.5f);
					}
				}
				Lamps(P, path, 40.0f, EnvSodium, { 1.0f, 0.6f, 0.25f }, false, true);
				break;
			}
			case Scenery::Forest:
			{
				Trees(P, path, 5.0f, 4.0f, 60.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Pine(m, p, h, false, P.R.Chance(0.5f) ? EnvLeafDark : EnvLeaf); }, 9.0f, 20.0f);
				Trees(P, path, 8.0f, 60.0f, 150.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Pine(m, p, h, false, P.R.Chance(0.6f) ? EnvLeafDark : EnvLeaf); }, 12.0f, 24.0f);
				Trees(P, path, 11.0f, 4.0f, 40.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { RoundTree(m, p, h, P.R.Chance(0.3f) ? EnvLeafLight : EnvLeaf); }, 7.0f, 12.0f);
				Along(P, path, 40.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(4.0f, 25.0f));

						if (P.Clear(p, 4.0f))
						{
							Rock(P.S.Flat(p), p, P.R.Range(1.0f, 3.0f), P.R, EnvRock);
							++P.Counts.Props;
						}
					});
				Along(P, path, 200.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(14.0f, 45.0f));

						if (P.Clear(p, 9.0f))
						{
							Chalet(P.S, p, YawOf(s.Forward), false);
							++P.Counts.Props;
						}
					});
				break;
			}
			case Scenery::Italian:
			{
				// Cypress avenues, villas, vineyards and stone walls.
				Along(P, path, 11.0f, 0.1f,
					[&](const TrackSample& s, float side)
					{
						if (s.Flags & TrackTunnel || std::abs(s.Curvature) > 0.006f)
						{
							return;
						}

						const glm::vec3 p = P.Beside(s, side, 4.5f);

						if (P.Clear(p, 1.5f))
						{
							Cypress(P.S.Flat(p), p, P.R.Range(10.0f, 14.0f));
							++P.Counts.Props;
						}
					});
				const int styles[] = { 2 };
				for (const float side : { -1.0f, 1.0f })
				{
					Buildings(P, path, side, 16.0f, 7.0f, 12.0f, styles, 1, Roof::Hip, EnvRoofTerracotta, 0.85f);
					Buildings(P, path, side, 44.0f, 8.0f, 16.0f, styles, 1, Roof::Hip, EnvRoofTerracotta, 0.65f);
					Buildings(P, path, side, 74.0f, 8.0f, 18.0f, styles, 1, Roof::Hip, EnvRoofTerracotta, 0.45f);
				}
				// Hill villages: a huddle of houses (and sometimes a tower) up off the road.
				Along(P, path, 240.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 centre = P.Beside(s, side, P.R.Range(90.0f, 170.0f));
						const float yaw = YawOf(s.Forward);
						const int houses = P.R.Int(5, 9);

						for (int k = 0; k < houses; ++k)
						{
							glm::vec3 p = centre + glm::vec3(P.R.Range(-28.0f, 28.0f), 0.0f, P.R.Range(-28.0f, 28.0f));
							p.y = P.S.Ground(p.x, p.z);
							const float w = P.R.Range(8.0f, 14.0f);
							const float d = P.R.Range(8.0f, 12.0f);

							const float radius = std::sqrt(w * w + d * d) * 0.5f;

							if (P.Clear(p, radius + 2.0f) && P.Free(p, radius * 0.8f))
							{
								P.Take(p, radius * 0.8f);
								const bool tower = k == 0 && P.R.Chance(0.4f);
								Building(P.S, p, yaw + P.R.Range(-0.3f, 0.3f), tower ? 6.0f : w, tower ? 6.0f : d, tower ? 22.0f : P.R.Range(6.0f, 13.0f), 2,
									Roof::Hip, EnvRoofTerracotta);
								++P.Counts.Props;
							}
						}

						for (int k = 0; k < 6; ++k)
						{
							glm::vec3 p = centre + glm::vec3(P.R.Range(-40.0f, 40.0f), 0.0f, P.R.Range(-40.0f, 40.0f));
							p.y = P.S.Ground(p.x, p.z);

							if (P.Clear(p, 2.0f))
							{
								Cypress(P.S.Flat(p), p, P.R.Range(9.0f, 14.0f));
							}
						}
					});
				Along(P, path, 70.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						// A vineyard: parallel rows running away from the road.
						const glm::vec3 p = P.Beside(s, side, P.R.Range(20.0f, 40.0f));

						if (!P.Clear(p, 22.0f))
						{
							return;
						}

						FlatMesh& m = P.S.Flat(p);
						const glm::vec3 out = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side;
						const glm::vec3 along = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));

						for (int row = -6; row <= 6; ++row)
						{
							const glm::vec3 c = p + along * (static_cast<float>(row) * 2.6f);
							const float ground = P.S.Ground(c.x, c.z);
							m.Box(glm::vec3(c.x, ground + 0.7f, c.z), { 0.35f, 0.7f, 16.0f }, Basis(along, glm::vec3(0, 1, 0)), EnvVine);
						}

						(void)out;
						++P.Counts.Props;
					});
				Trees(P, path, 15.0f, 8.0f, 90.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvLeaf, 1.3f); }, 4.0f, 6.0f);
				Trees(P, path, 24.0f, 30.0f, 140.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { Cypress(m, p, h); }, 8.0f, 13.0f);
				if (!branch)
				{
					for (const float side : { -1.0f, 1.0f })
					{
						for (int i = 0; i + 6 < static_cast<int>(path.Samples.size()); i += 6)
						{
							const auto& a = path.Samples[static_cast<std::size_t>(i)];
							const auto& b = path.Samples[static_cast<std::size_t>(i + 6)];

							if ((a.Flags | b.Flags) & (TrackTunnel | TrackNoWallLeft | TrackNoWallRight))
							{
								continue;
							}

							const glm::vec3 pa = P.Beside(a, side, 2.4f);
							const glm::vec3 pb = P.Beside(b, side, 2.4f);

							if (P.Clear(pa, 0.5f) && P.Clear(pb, 0.5f))
							{
								StoneWall(P.S.Flat(pa), pa, pb);
							}
						}
					}
					Along(P, path, 420.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							// A bell tower.
							const glm::vec3 p = P.Beside(s, side, 30.0f);

							if (P.Clear(p, 6.0f))
							{
								Building(P.S, p, YawOf(s.Forward), 6.0f, 6.0f, 26.0f, 2, Roof::Hip, EnvRoofTerracotta);
								++P.Counts.Props;
							}
						});
				}
				break;
			}
			case Scenery::Freeway:
			{
				Lamps(P, path, 42.0f, EnvSodium, { 1.0f, 0.62f, 0.28f }, true, true);
				if (!branch)
				{
					int k = 0;
					for (float d = 300.0f; d < path.Length - 50.0f; d += 520.0f, ++k)
					{
						const int index = std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
						const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];

						if (!(s.Flags & TrackTunnel))
						{
							Gantry(P.S.Flat(s.Position), s.Position, glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)), s.HalfWidth + 2.5f, 7.5f,
								k % 2 ? EnvSignBlue : EnvSignGreen, false);
							++P.Counts.Props;
						}
					}
					Along(P, path, 240.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 12.0f);

							if (P.Clear(p, 6.0f))
							{
								Billboard(P.S.Flat(p), p, YawOf(-glm::vec3(s.Right.x, 0, s.Right.z) * side) + 0.4f * side, EnvBillboard0 + P.R.Int(0, 3), 7.0f, true);
							}
						});
				}
				{
					const int styles[] = { 0, 1 };
					for (const float side : { -1.0f, 1.0f })
					{
						Buildings(P, path, side, 40.0f, 15.0f, 45.0f, styles, 2, Roof::Flat, EnvRoofDark, 0.8f);
						Buildings(P, path, side, 85.0f, 25.0f, 80.0f, styles, 2, Roof::Flat, EnvRoofDark, 0.65f);
						Buildings(P, path, side, 130.0f, 30.0f, 110.0f, styles, 2, Roof::Flat, EnvRoofDark, 0.5f);
					}
				}
				Trees(P, path, 14.0f, 8.0f, 40.0f, [&](FlatMesh& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvLeafDark); }, 6.0f, 10.0f);
				break;
			}
			}
		}

		// The start gantry and corner chevrons on the main loop.
		const TrackPath& main = track.Main();
		{
			const TrackSample& s = main.Samples[0];
			Gantry(sink.Flat(s.Position), s.Position + s.Forward * 6.0f, glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)), s.HalfWidth + 2.0f, 7.0f, EnvAccent,
				true);
		}

		for (int pi = 0; pi < track.GetPathCount(); ++pi)
		{
			const TrackPath& path = track.GetPath(pi);
			int lastPlaced = -100;

			for (int i = 0; i < static_cast<int>(path.Samples.size()); ++i)
			{
				const TrackSample& s = path.Samples[static_cast<std::size_t>(i)];

				if (std::abs(s.Curvature) < 1.0f / 110.0f || i - lastPlaced < 6 || (s.Flags & TrackTunnel))
				{
					continue;
				}

				const float turn = s.Curvature > 0.0f ? 1.0f : -1.0f;
				// On the outside of the bend.
				const float side = -turn;

				if (s.Flags & (side > 0 ? TrackNoWallRight : TrackNoWallLeft))
				{
					continue;
				}

				const glm::vec3 right = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z));
				glm::vec3 p = s.Position + right * side * (s.HalfWidth + 1.1f);
				p.y = s.Position.y + s.Right.y * side * s.HalfWidth;
				const glm::vec3 facing = -glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
				// The board faces the oncoming driver; its right is the driver's right.
				Chevron(sink.Flat(p), p, facing, right, turn);
				lastPlaced = i;
			}
		}

		return P.Counts;
	}

	void BuildBackdrop(const Track& track, PropSink& sink, const glm::vec2& centre, float radius)
	{
		const TrackTheme& theme = track.GetTheme();
		Rng rng(theme.Seed * 977u + 5u);
		const int count = 36;

		for (int i = 0; i < count; ++i)
		{
			const float a = glm::two_pi<float>() * (static_cast<float>(i) + rng.Range(-0.3f, 0.3f)) / count;
			const float r = radius * rng.Range(1.0f, 1.25f);
			const glm::vec3 p(centre.x + std::cos(a) * r, 0.0f, centre.y + std::sin(a) * r);
			const float base = sink.Ground(p.x, p.z) - 6.0f;
			FlatMesh& m = sink.Flat(p);

			switch (theme.Kind)
			{
			case Scenery::Alpine:
			{
				const float h = rng.Range(160.0f, 320.0f);
				const float w = h * rng.Range(0.8f, 1.3f);
				m.Cone(glm::vec3(p.x, base, p.z), { 0, 1, 0 }, w, 0.0f, h, 6, EnvRockDark);
				m.Cone(glm::vec3(p.x, base + h * 0.55f, p.z), { 0, 1, 0 }, w * 0.47f, 0.0f, h * 0.46f, 6, EnvSnow);
				break;
			}
			case Scenery::Canyon:
			{
				const float h = rng.Range(50.0f, 120.0f);
				m.Cone(glm::vec3(p.x, base, p.z), { 0, 1, 0 }, h * 1.6f, h * 1.2f, h, 7, EnvRock);
				break;
			}
			case Scenery::Forest:
			case Scenery::Italian:
			{
				const float h = rng.Range(60.0f, 140.0f);
				m.Cone(glm::vec3(p.x, base, p.z), { 0, 1, 0 }, h * 2.2f, h * 0.3f, h, 8, theme.Kind == Scenery::Forest ? EnvLeafDark : EnvLeaf);
				break;
			}
			case Scenery::City:
			case Scenery::Freeway:
			case Scenery::Eastern:
			case Scenery::Refinery:
			{
				// A skyline of towers.
				for (int k = 0; k < 3; ++k)
				{
					const glm::vec3 q = p + glm::vec3(rng.Range(-40.0f, 40.0f), 0, rng.Range(-40.0f, 40.0f));
					const float h = theme.Kind == Scenery::Refinery ? rng.Range(20.0f, 50.0f) : rng.Range(60.0f, 180.0f);
					const float w = rng.Range(14.0f, 30.0f);
					Building(sink, glm::vec3(q.x, base, q.z), a, w, w, h, theme.Kind == Scenery::Eastern ? 3 : 0, Roof::Flat, EnvRoofDark);

					if (theme.Night && rng.Chance(0.4f))
					{
						sink.Flat(q).Box(glm::vec3(q.x, base + h + 3.0f, q.z), { 0.6f, 0.6f, 0.6f }, glm::mat3(1.0f), EnvBeacon);
					}
				}
				break;
			}
			default:
			{
				const float h = rng.Range(30.0f, 80.0f);
				m.Cone(glm::vec3(p.x, base, p.z), { 0, 1, 0 }, h * 2.5f, h * 0.4f, h, 7, EnvRock);
				break;
			}
			}
		}
	}

} // namespace Game::Racing
