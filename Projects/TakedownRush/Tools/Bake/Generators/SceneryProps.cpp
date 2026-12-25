#include "Tools/Bake/Generators/SceneryProps.h"
#include "Tools/Bake/Generators/LocalPlaces.h"
#include "Tools/Bake/Generators/SceneryLife.h"
#include "Tools/Bake/Generators/BywayProps.h"
#include "Racing/CourseFile.h"

#include "Racing/Making.h"
#include "Tools/Bake/Generators/SceneryTextures.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <iterator>
#include <memory>
#include <random>
#include <set>
#include <string>

namespace TakedownRush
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

		// One of the props that are models of their own.
		bool Put(PropSink& s, const std::string& name, const glm::vec3& at, float yaw, float scale = 1.0f) { return s.Stand && s.Stand(name, at, yaw, scale); }

		// 1 .. count, by where it stands.
		std::string Which(const glm::vec3& p, int count)
		{
			const auto pick = static_cast<std::uint32_t>(std::abs(p.x * 17.3f + p.z * 41.9f));
			return " " + std::to_string(1 + static_cast<int>(pick % static_cast<std::uint32_t>(count)));
		}

		float AnyTurn(const glm::vec3& p) { return std::fmod(std::abs(p.x * 3.1f + p.z * 5.7f), glm::two_pi<float>()); }

		template <std::size_t N> int Nearest(const float (&values)[N], float value)
		{
			return static_cast<int>(std::min_element(std::begin(values), std::end(values), [value](float a, float b) { return std::abs(a - value) < std::abs(b - value); }) - std::begin(values));
		}

		constexpr int TreeModels = 4; // Of each kind.
		constexpr int RockModels = 5;

		// --- Vegetation -------------------------------------------------------------------

		// A foliage card: `root` is the middle of the edge it grows from, `along` its length and
		// `across` half its width. Lit as part of the crown around `heart`, not as a flat board.
		void LeafCard(UvMesh& u, int cell, const glm::vec3& root, const glm::vec3& along, const glm::vec3& across, const glm::vec3& heart, float bend = 0.0f)
		{
			const glm::vec2 size(1.0f / FoliageColumns, 1.0f / FoliageRows);
			const glm::vec2 lo = glm::vec2(static_cast<float>(cell % FoliageColumns), static_cast<float>(cell / FoliageColumns)) * size + 0.002f;
			const glm::vec2 hi = lo + size - 0.004f;
			const int steps = bend != 0.0f ? 3 : 1;
			const float length = glm::length(along);

			for (int i = 0; i < steps; ++i)
			{
				const float t0 = static_cast<float>(i) / static_cast<float>(steps);
				const float t1 = static_cast<float>(i + 1) / static_cast<float>(steps);
				const auto at = [&](float t, float side)
				{
					const glm::vec3 p = root + along * t + across * side - glm::vec3(0, bend * length * t * t, 0);
					const glm::vec3 n = glm::normalize(p - heart + glm::vec3(0, 0.35f * length + 0.01f, 0));
					return UvMesh::Vertex{ p, n, { glm::mix(lo.x, hi.x, side * 0.5f + 0.5f), glm::mix(hi.y, lo.y, t) } };
				};
				u.QuadSmooth(at(t0, -1.0f), at(t0, 1.0f), at(t1, 1.0f), at(t1, -1.0f));
			}
		}

		// Repeatable per-tree variation from where it stands.
		Rng TreeRng(const glm::vec3& p)
		{
			return Rng(static_cast<std::uint32_t>(static_cast<std::int64_t>(std::floor(p.x * 8.0f)) * 73856093 ^ static_cast<std::int64_t>(std::floor(p.z * 8.0f)) * 19349663));
		}

		void Limb(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, float ra, float rb, int segments, int swatch)
		{
			const glm::vec3 d = b - a;
			const float length = glm::length(d);

			if (length > 1e-3f)
			{
				m.Cone(a, d / length, ra, rb, length, segments, swatch);
			}
		}

		void Pine(PropSink& s, const glm::vec3& p, float h, bool snow, int leaf)
		{
			if (Put(s, (h > 14.0f ? "Tall Pine" : "Pine") + Which(p, TreeModels), p, AnyTurn(p), h / (h > 14.0f ? 18.0f : 11.0f)))
			{
				return;
			}

			(void)leaf;
			Rng rng = TreeRng(p);
			FlatMesh& m = s.Flat(p);
			UvMesh& u = s.Leaf(p);
			Limb(m, p - glm::vec3(0, 0.6f, 0), p + glm::vec3(0, h * 0.93f, 0), h * 0.024f, h * 0.003f, 6, EnvTrunk);
			(void)snow; // Snowy tracks grow snowy boughs (MakeFoliageAtlas).
			const int boughs = h > 14.0f ? 46 : 36;
			const float widest = h * rng.Range(0.17f, 0.25f);
			const float turn = rng.Range(0.0f, 6.28f);
			const float bare = rng.Range(0.08f, 0.2f); // Where the living boughs start.

			for (int k = 0; k < boughs; ++k)
			{
				// Boughs wind up the trunk, no two alike: long and hanging low down, short and
				// reaching up near the top.
				const float t = (static_cast<float>(k) + rng.Range(0.0f, 0.9f)) / static_cast<float>(boughs);
				const float up = glm::mix(bare, 0.97f, std::pow(t, 0.86f));
				const float a = turn + 2.39996f * static_cast<float>(k) + rng.Range(-0.35f, 0.35f);
				const float r = (widest * std::pow(1.0f - t, 0.82f) + h * 0.022f) * rng.Range(0.62f, 1.18f);
				const glm::vec3 out(std::cos(a), 0.0f, std::sin(a));
				const glm::vec3 side(-out.z, 0.0f, out.x);
				const float pitch = glm::mix(-0.34f, 0.5f, t) + rng.Range(-0.12f, 0.12f);
				const glm::vec3 root = p + glm::vec3(0, h * up, 0);
				const glm::vec3 along = (out + glm::vec3(0, pitch, 0)) * r;
				const glm::vec3 heart = p + glm::vec3(0, h * up - r * 0.35f, 0);
				// Two sprays rolled against each other: a bough has depth from every side.
				const float roll = rng.Range(0.35f, 0.7f);
				LeafCard(u, LeafBough, root, along, (side * std::cos(roll) + glm::vec3(0, std::sin(roll), 0)) * r * 0.42f, heart, 0.2f);
				LeafCard(u, LeafBough, root, along * 0.92f, (side * std::cos(roll) - glm::vec3(0, std::sin(roll), 0)) * r * 0.42f, heart, 0.26f);
			}

			for (int k = 0; k < 2; ++k)
			{
				const float a = turn + static_cast<float>(k) * glm::half_pi<float>();
				LeafCard(u, LeafBough, p + glm::vec3(0, h * 0.87f, 0), { 0, h * 0.15f, 0 }, glm::vec3(std::cos(a), 0, std::sin(a)) * h * 0.028f, p + glm::vec3(0, h * 0.85f, 0));
			}
		}

		// A broadleaf tree: a forked trunk under a crown of leaf sprays.
		void RoundTree(PropSink& s, const glm::vec3& p, float h, int leaf, float width = 1.0f)
		{
			if (Put(s, (leaf == EnvBlossom ? "Blossom Tree" : width > 1.2f ? "Wide Tree" : width < 0.9f ? "Street Tree" : "Tree") + Which(p, TreeModels), p, AnyTurn(p), h / 8.0f))
			{
				return;
			}

			Rng rng = TreeRng(p);
			FlatMesh& m = s.Flat(p);
			UvMesh& u = s.Leaf(p);
			const int cell = leaf == EnvBlossom ? LeafBlossom : LeafClump;
			const glm::vec3 fork = p + glm::vec3(rng.Range(-0.04f, 0.04f) * h, h * rng.Range(0.3f, 0.38f), rng.Range(-0.04f, 0.04f) * h);
			Limb(m, p - glm::vec3(0, 0.5f, 0), fork, h * 0.034f, h * 0.022f, 7, EnvTrunk);
			const glm::vec3 heart = p + glm::vec3(0, h * 0.64f, 0);
			const glm::vec3 radius(h * 0.3f * width, h * 0.3f, h * 0.3f * width);
			const int limbs = 5;

			for (int k = 0; k < limbs; ++k)
			{
				const float a = glm::two_pi<float>() * (static_cast<float>(k) + rng.Range(-0.3f, 0.3f)) / limbs;
				const glm::vec3 tip = heart + glm::vec3(std::cos(a) * radius.x * 0.7f, rng.Range(-0.1f, 0.45f) * radius.y, std::sin(a) * radius.z * 0.7f);
				Limb(m, fork, tip, h * 0.015f, h * 0.004f, 5, EnvTrunk);
			}

			const int cards = 24;

			for (int k = 0; k < cards; ++k)
			{
				// Evenly over the crown (a Fibonacci sphere), each spray facing its own way.
				const float y = 1.0f - 2.0f * (static_cast<float>(k) + 0.5f) / cards;
				const float a = static_cast<float>(k) * 2.39996f + rng.Range(-0.3f, 0.3f);
				const float ring = std::sqrt(std::max(1.0f - y * y, 0.0f));
				const glm::vec3 out(std::cos(a) * ring, y * 0.85f, std::sin(a) * ring);
				const glm::vec3 centre = heart + out * radius * rng.Range(0.5f, 0.82f);
				const float size = h * rng.Range(0.17f, 0.23f) * (0.7f + 0.3f * width);
				const float roll = rng.Range(0.0f, 6.28f);
				const glm::vec3 n = glm::normalize(out + glm::vec3(rng.Range(-0.6f, 0.6f), rng.Range(-0.3f, 0.6f), rng.Range(-0.6f, 0.6f)));
				const glm::vec3 t = glm::normalize(glm::cross(n, std::abs(n.y) > 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0)));
				const glm::vec3 b = glm::cross(n, t);
				const glm::vec3 along = (t * std::cos(roll) + b * std::sin(roll)) * size;
				const glm::vec3 across = (b * std::cos(roll) - t * std::sin(roll)) * size;
				LeafCard(u, cell, centre - along, along * 2.0f, across, heart - glm::vec3(0, radius.y * 0.5f, 0));
			}
		}

		void Cypress(PropSink& s, const glm::vec3& p, float h)
		{
			if (Put(s, "Cypress" + Which(p, TreeModels), p, AnyTurn(p), h / 12.0f))
			{
				return;
			}

			Rng rng = TreeRng(p);
			UvMesh& u = s.Leaf(p);
			Limb(s.Flat(p), p - glm::vec3(0, 0.4f, 0), p + glm::vec3(0, h * 0.12f, 0), h * 0.018f, h * 0.014f, 6, EnvTrunk);
			const float turn = rng.Range(0.0f, 3.0f);

			for (int k = 0; k < 5; ++k)
			{
				const float a = turn + glm::pi<float>() * static_cast<float>(k) / 5.0f;
				const glm::vec3 across = glm::vec3(std::cos(a), 0, std::sin(a)) * h * 0.17f;
				LeafCard(u, LeafColumn, p + glm::vec3(0, h * 0.03f, 0), { 0, h * 0.97f, 0 }, across, p + glm::vec3(0, h * 0.4f, 0));
			}
		}

		void Palm(PropSink& s, const glm::vec3& p, float h, float lean, float yaw)
		{
			if (Put(s, "Palm" + Which(p, TreeModels), p, yaw, h / 11.0f))
			{
				return;
			}

			Rng rng = TreeRng(p);
			FlatMesh& m = s.Flat(p);
			UvMesh& u = s.Leaf(p);
			const glm::vec3 dir = RotY(yaw) * glm::vec3(0, 0, -1);
			glm::vec3 a = p - glm::vec3(0, 0.4f, 0);
			const int segments = 8;

			for (int i = 0; i < segments; ++i)
			{
				const float t = static_cast<float>(i + 1) / segments;
				const glm::vec3 b = p + glm::vec3(0, h * t, 0) + dir * (lean * t * t * h);
				// Each ring of old fronds flares a little over the one below.
				const float r = 0.2f + 0.16f * (1.0f - t);
				Limb(m, a, b, r * (i == 0 ? 1.35f : 0.94f), r * 1.04f, 8, EnvTrunk);
				a = b;
			}

			const glm::vec3 top = a;
			const int fronds = 17;

			for (int k = 0; k < fronds; ++k)
			{
				const float ang = static_cast<float>(k) * 2.39996f;
				const float lift = 1.0f - static_cast<float>(k) / fronds; // Young ones stand up, old ones hang.
				const glm::vec3 out(std::cos(ang), 0.0f, std::sin(ang));
				const glm::vec3 side(-out.z, 0.0f, out.x);
				const float length = rng.Range(3.0f, 3.9f);
				const glm::vec3 along = glm::normalize(out + glm::vec3(0, glm::mix(-0.25f, 1.1f, lift), 0)) * length;
				LeafCard(u, LeafFrond, top + glm::vec3(0, 0.1f, 0), along, side * length * 0.24f, top - glm::vec3(0, 1.2f, 0), 0.42f);
			}
		}

		void Cactus(PropSink& s, const glm::vec3& p, float h, float yaw)
		{
			if (Put(s, "Cactus", p, yaw, h / 4.5f))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			const glm::mat3 r = RotY(yaw);
			const auto stalk = [&](const glm::vec3& a, const glm::vec3& b, float radius)
			{
				Limb(m, a, b, radius, radius, 10, EnvCactus);
				m.Lathe({ { radius, 0.0f }, { radius * 0.82f, radius * 0.6f }, { radius * 0.4f, radius * 0.95f }, { 0.0f, radius * 1.05f } }, 10, EnvCactus, b);
			};
			stalk(p - glm::vec3(0, 0.3f, 0), p + glm::vec3(0, h, 0), h * 0.065f);

			for (const float side : { 1.0f, -1.0f })
			{
				const float y = h * (side > 0 ? 0.42f : 0.56f);
				const glm::vec3 out = r * glm::vec3(side, 0, 0);
				const glm::vec3 elbow = p + out * h * 0.2f + glm::vec3(0, y + h * 0.03f, 0);
				Limb(m, p + glm::vec3(0, y, 0), elbow, h * 0.045f, h * 0.045f, 9, EnvCactus);
				stalk(elbow - glm::vec3(0, h * 0.03f, 0), elbow + glm::vec3(0, h * (side > 0 ? 0.32f : 0.2f), 0), h * 0.045f);
			}
		}

		void Bush(PropSink& s, const glm::vec3& p, float size, int leaf)
		{
			Rng rng = TreeRng(p);
			UvMesh& u = s.Leaf(p);
			const float turn = rng.Range(0.0f, 3.0f);

			for (int k = 0; k < 4; ++k)
			{
				const float a = turn + glm::pi<float>() * static_cast<float>(k) / 4.0f;
				const glm::vec3 across = glm::vec3(std::cos(a), 0, std::sin(a)) * size * 1.25f;
				LeafCard(u, leaf == EnvBlossom ? LeafBlossom : LeafShrub, p - glm::vec3(0, size * 0.25f, 0), { 0, size * 1.7f, 0 }, across, p);
			}
		}

		void Tuft(PropSink& s, const glm::vec3& p, float size, bool dry)
		{
			Rng rng = TreeRng(p);
			UvMesh& u = s.Leaf(p);
			const float turn = rng.Range(0.0f, 3.0f);

			for (int k = 0; k < 2; ++k)
			{
				const float a = turn + glm::half_pi<float>() * static_cast<float>(k);
				LeafCard(u, dry ? LeafWeeds : LeafGrass, p - glm::vec3(0, 0.06f, 0), { 0, size, 0 }, glm::vec3(std::cos(a), 0, std::sin(a)) * size * 0.9f, p - glm::vec3(0, size, 0));
			}
		}

		// Smooth 3D value noise, -1..1.
		float Bumps(const glm::vec3& p)
		{
			const glm::vec3 i = glm::floor(p);
			const glm::vec3 f = p - i;
			const glm::vec3 w = f * f * (3.0f - 2.0f * f);
			const auto h = [&](float x, float y, float z)
			{
				const glm::vec3 q = i + glm::vec3(x, y, z);
				return glm::fract(std::sin(glm::dot(q, glm::vec3(127.1f, 311.7f, 74.7f))) * 43758.5453f);
			};
			const float a = glm::mix(glm::mix(h(0, 0, 0), h(1, 0, 0), w.x), glm::mix(h(0, 1, 0), h(1, 1, 0), w.x), w.y);
			const float b = glm::mix(glm::mix(h(0, 0, 1), h(1, 0, 1), w.x), glm::mix(h(0, 1, 1), h(1, 1, 1), w.x), w.y);
			return glm::mix(a, b, w.z) * 2.0f - 1.0f;
		}

		// A grid of points `rings` x `sides` closed around, smooth normals from its neighbours.
		template <typename F> void Skin(UvMesh& u, int rings, int sides, float tile, F&& point)
		{
			const auto vertex = [&](int r, int k)
			{
				const glm::vec3 p = point(r, k);
				const glm::vec3 du = point(r, k + 1) - point(r, k - 1);
				const glm::vec3 dv = point(std::min(r + 1, rings), k) - point(std::max(r - 1, 0), k);
				glm::vec3 n = glm::cross(dv, du);
				n = glm::length(n) > 1e-6f ? glm::normalize(n) : glm::vec3(0, 1, 0);
				// Walls take the strata across, tops the plan.
				const glm::vec2 uv = std::abs(n.y) > 0.75f ? glm::vec2(p.x, p.z) / tile : glm::vec2((std::abs(n.x) > std::abs(n.z) ? p.z : p.x) / tile, -p.y / tile);
				return UvMesh::Vertex{ p, n, uv };
			};

			for (int r = 0; r < rings; ++r)
			{
				for (int k = 0; k < sides; ++k)
				{
					u.QuadSmooth(vertex(r, k + 1), vertex(r, k), vertex(r + 1, k), vertex(r + 1, k + 1));
				}
			}
		}

		void Rock(PropSink& s, const glm::vec3& p, float size, Rng& rng, int swatch)
		{
			(void)swatch;
			const glm::vec3 stretch(rng.Range(0.8f, 1.25f), rng.Range(0.55f, 0.95f), rng.Range(0.8f, 1.25f));
			const glm::vec3 offset(rng.Range(0.0f, 90.0f), rng.Range(0.0f, 90.0f), rng.Range(0.0f, 90.0f));

			if (Put(s, "Rock" + Which(p, RockModels), p, AnyTurn(p), size / 2.0f))
			{
				return;
			}

			const int rings = 7;
			const int sides = 12;
			Skin(s.Rock(p), rings, sides, 5.0f,
				[&](int r, int k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>((k % sides + sides) % sides) / sides;
					const float e = glm::mix(-0.35f, 1.0f, static_cast<float>(r) / rings) * glm::half_pi<float>();
					const glm::vec3 d(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e));
					// Broken faces: big lumps cut flat, then rubble.
					const float lump = Bumps(d * 1.3f + offset);
					const float grit = Bumps(d * 3.4f + offset);
					return p + d * stretch * size * (1.0f + 0.42f * std::clamp(lump * 1.6f, -0.6f, 0.45f) + 0.13f * grit);
				});
		}

		constexpr float ButteShapes[] = { 2.0f, 3.0f, 4.2f, 6.0f }; // How high for its radius.

		// A butte: ledges of hard rock over eroded slopes.
		void Mesa(PropSink& s, const glm::vec3& p, float radius, float h, Rng& rng)
		{
			const glm::vec3 offset(rng.Range(0.0f, 90.0f), rng.Range(0.0f, 90.0f), rng.Range(0.0f, 90.0f));

			if (Put(s, "Butte " + std::to_string(1 + Nearest(ButteShapes, h / radius)), p, AnyTurn(p), radius / 6.0f))
			{
				return;
			}

			const int rings = 13;
			const int sides = 28;
			const float profile[rings + 1] = { 1.55f, 1.32f, 1.12f, 1.0f, 0.98f, 0.9f, 0.88f, 0.79f, 0.77f, 0.75f, 0.73f, 0.66f, 0.4f, 0.0f };
			const float level[rings + 1] = { -0.06f, 0.08f, 0.2f, 0.3f, 0.44f, 0.46f, 0.6f, 0.63f, 0.78f, 0.9f, 0.97f, 1.0f, 1.01f, 1.015f };
			Skin(s.Rock(p), rings, sides, 26.0f,
				[&](int r, int k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>((k % sides + sides) % sides) / sides;
					const glm::vec3 d(std::cos(a), 0.0f, std::sin(a));
					const float wide = 1.0f + 0.3f * Bumps(d * 1.5f + offset) + 0.12f * Bumps(d * 5.0f + offset + glm::vec3(0, level[r] * 2.0f, 0));
					return p + d * radius * profile[r] * wide + glm::vec3(0, h * level[r] + (r > 0 && r < 11 ? 1.2f * Bumps(d * 4.0f + offset * 2.0f) : 0.0f), 0);
				});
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

		// Facade walls: whole windows and floors of an atlas module, starting at a random window so
		// neighbours differ, split where the module wraps. `floor0`: which floor of the module is at
		// the bottom (0 its lowest).
		void FacadeWall(UvMesh& u, const glm::vec3& bottomLeft, const glm::vec3& right, float length, float height, int style, int window0 = 0, int floor0 = 0)
		{
			const glm::vec2 origin = FacadeOrigin(style);
			const glm::vec2 span = FacadeSpan();
			const glm::vec3 up(0, 1, 0);
			const float windows = std::max(1.0f, std::round(length / FacadeWindow));
			const float floors = height / FacadeFloor;
			const float inset = 0.0002f;

			for (float y = 0.0f; y < floors - 0.01f;)
			{
				const float fy = std::fmod(y + static_cast<float>(floor0), 8.0f);
				const float y1 = std::min(floors, y + (8.0f - fy));

				for (float x = 0.0f; x < windows - 0.01f;)
				{
					const float fx = std::fmod(x + static_cast<float>(window0), 8.0f);
					const float x1 = std::min(windows, x + (8.0f - fx));
					const float ma = x / windows * length;
					const float mb = x1 / windows * length;
					const glm::vec2 lo = origin + span * glm::vec2(fx / 8.0f, 1.0f - (fy + y1 - y) / 8.0f) + inset;
					const glm::vec2 hi = origin + span * glm::vec2((fx + x1 - x) / 8.0f, 1.0f - fy / 8.0f) - inset;
					const glm::vec3 a = bottomLeft + right * ma + up * (y * FacadeFloor);
					const glm::vec3 b = bottomLeft + right * mb + up * (y * FacadeFloor);
					const glm::vec3 c = bottomLeft + right * mb + up * (y1 * FacadeFloor);
					const glm::vec3 d = bottomLeft + right * ma + up * (y1 * FacadeFloor);
					u.Quad(a, b, c, d, { lo.x, hi.y }, hi, { hi.x, lo.y }, lo);
					x = x1;
				}

				y = y1;
			}
		}

		void FacadeBox(UvMesh& u, const glm::vec3& base, const glm::mat3& r, float hw, float hd, float height, int style, int window0, int floor0)
		{
			const glm::vec3 ax = r * glm::vec3(1, 0, 0);
			const glm::vec3 az = r * glm::vec3(0, 0, 1);
			// +Z face (seen from +Z: right is +X), then +X, -Z, -X.
			FacadeWall(u, base - ax * hw + az * hd, ax, hw * 2.0f, height, style, window0, floor0);
			FacadeWall(u, base + ax * hw + az * hd, -az, hd * 2.0f, height, style, window0 + 3, floor0);
			FacadeWall(u, base + ax * hw - az * hd, -ax, hw * 2.0f, height, style, window0 + 5, floor0);
			FacadeWall(u, base - ax * hw - az * hd, az, hd * 2.0f, height, style, window0 + 2, floor0);
		}

		enum class Roof
		{
			Flat,
			Hip,
			Pagoda,
		};

		// A string course: a thin slab proud of the wall all the way round.
		void Course(FlatMesh& m, const glm::vec3& at, const glm::mat3& r, float hw, float hd, float proud, float height, int swatch)
		{
			m.Box(at + r * glm::vec3(0, 0, hd), { hw + proud, height, proud }, r, swatch);
			m.Box(at - r * glm::vec3(0, 0, hd), { hw + proud, height, proud }, r, swatch);
			m.Box(at + r * glm::vec3(hw, 0, 0), { proud, height, hd + proud }, r, swatch);
			m.Box(at - r * glm::vec3(hw, 0, 0), { proud, height, hd + proud }, r, swatch);
		}

		// What stands on a flat roof: plant rooms, chillers, ducts, a water tank, aerials.
		void RoofPlant(FlatMesh& m, const glm::vec3& top, const glm::mat3& r, float hw, float hd, Rng& rng)
		{
			const auto spot = [&](float margin)
			{
				return top + r * glm::vec3(rng.Range(-1.0f, 1.0f) * std::max(hw - margin, 0.1f), 0.0f, rng.Range(-1.0f, 1.0f) * std::max(hd - margin, 0.1f));
			};

			// The stair head, clear of the parapet; no other plant stands in it.
			glm::vec3 house(0.0f);
			glm::vec3 houseHalf(0.0f);

			if (hw > 4.5f && hd > 4.5f)
			{
				const float lift = rng.Range(1.3f, 2.2f);
				house = spot(4.0f);
				houseHalf = { rng.Range(1.8f, 3.0f), lift, rng.Range(1.6f, 2.6f) };
				m.Box(house + glm::vec3(0, lift, 0), houseHalf, r, EnvConcrete);
			}

			for (int k = rng.Int(2, 4); k > 0; --k)
			{
				const glm::vec3 at = spot(1.8f);

				if (const glm::vec3 off = glm::abs(glm::transpose(r) * (at - house)); houseHalf.y > 0.0f && off.x < houseHalf.x + 1.2f && off.z < houseHalf.z + 0.9f)
				{
					continue;
				}

				m.Box(at + glm::vec3(0, 0.75f, 0), { 1.1f, 0.55f, 0.8f }, r, EnvMetal);
				m.Cylinder(at + glm::vec3(0, 1.36f, 0), { 0, 1, 0 }, 0.5f, 0.08f, 12, EnvMetalDark, EnvMetalDark);
				m.Box(at + glm::vec3(0, 0.1f, 0), { 0.9f, 0.1f, 0.6f }, r, EnvMetalDark);
			}

			if (rng.Chance(0.35f) && hw > 4.0f)
			{
				// A timber water tank on legs, beside the stair head.
				glm::vec3 at = spot(2.4f);

				if (const glm::vec3 off = glm::transpose(r) * (at - house); houseHalf.y > 0.0f && std::abs(off.x) < houseHalf.x + 1.8f && std::abs(off.z) < houseHalf.z + 1.8f)
				{
					at += r * glm::vec3((glm::dot(house - top, r[0]) > 0.0f ? -1.0f : 1.0f) * (houseHalf.x + 1.8f + std::abs(off.x)), 0.0f, 0.0f);
				}

				// No room beside it: then there is none.
				const glm::vec3 from = glm::abs(glm::transpose(r) * (at - top));
				const bool fits = from.x < hw - 1.6f && from.z < hd - 1.6f;

				for (int k = 0; k < 4 && fits; ++k)
				{
					m.Box(at + glm::vec3(k % 2 ? 1.0f : -1.0f, 1.2f, k / 2 ? 1.0f : -1.0f), { 0.09f, 1.2f, 0.09f }, glm::mat3(1.0f), EnvMetalDark);
				}

				if (fits)
				{
					m.Cylinder(at + glm::vec3(0, 3.7f, 0), { 0, 1, 0 }, 1.5f, 1.35f, 16, EnvWood, EnvWoodDark);
					m.Cone(at + glm::vec3(0, 5.05f, 0), { 0, 1, 0 }, 1.65f, 0.05f, 0.9f, 16, EnvRoofDark);
				}
			}

			for (int k = rng.Int(0, 3); k > 0; --k)
			{
				m.Cylinder(spot(1.0f) + glm::vec3(0, 2.2f, 0), { 0, 1, 0 }, 0.05f, 2.2f, 5, EnvMetalDark, EnvMetalDark);
			}
		}

		// `front`: it stands on the street, with shops (or a tall lobby) along the ground.
		// A footing under a w x d rectangle standing at `base`: from the lowest ground under its
		// corners up to its floor.
		void Footing(PropSink& s, const glm::vec3& base, const glm::mat3& r, float hw, float hd, int swatch, float rise = 0.2f)
		{
			float low = s.Ground(base.x, base.z);

			for (const float x : { -1.0f, 0.0f, 1.0f })
			{
				for (const float z : { -1.0f, 0.0f, 1.0f })
				{
					const glm::vec3 q = base + r * glm::vec3(x * hw, 0, z * hd);
					low = std::min(low, s.Ground(q.x, q.z));
				}
			}

			const float bottom = std::min(low, base.y) - 0.8f;
			const float top = base.y + rise;
			s.Flat(base).Box({ base.x, (bottom + top) * 0.5f, base.z }, { hw, (top - bottom) * 0.5f, hd }, r, swatch);
		}

		// Buildings that touch must not share the plane of a wall or a roof (z-fighting): the small step
		// off the plot that keeps this one furthest from its neighbours' planes.
		glm::vec3 OwnLine(PropSink& s, WallLines mine)
		{
			constexpr float Enough = 0.035f;
			const auto widest = [](const WallLines& w) { return *std::max_element(w.Out[0].begin(), w.Out[0].end()) + *std::max_element(w.Out[1].begin(), w.Out[1].end()); };
			std::vector<const WallLines*> near;

			for (const WallLines& other : s.Walls)
			{
				if (glm::length(glm::vec2(other.At.x - mine.At.x, other.At.z - mine.At.z)) < widest(other) + widest(mine))
				{
					near.push_back(&other);
				}
			}

			glm::vec3 step(0.0f);

			for (int axis = 0; axis < 3; ++axis)
			{
				float best = -1.0f;

				for (int k = 0; k < (axis == 1 ? 9 : 21); ++k)
				{
					// 0, 0.04, -0.04, 0.08 ... and only up for the floors.
					const float move = axis == 1 ? 0.025f * static_cast<float>(k) : 0.04f * static_cast<float>((k + 1) / 2) * (k % 2 ? 1.0f : -1.0f);
					float gap = 1.0f;

					for (const WallLines* other : near)
					{
						if (axis == 1)
						{
							// Slabs, cornices and parapets, on any floor.
							for (const float rise : { 0.0f, 0.13f, 0.19f, 0.32f, 0.88f, 1.07f, 1.2f })
							{
								for (const float way : { -1.0f, 1.0f })
								{
									const float off = mine.At.y + move - other->At.y + rise * way;
									gap = std::min(gap, std::abs(off - std::round(off / FacadeFloor) * FacadeFloor));
								}
							}

							continue;
						}

						const glm::vec3 middle = (mine.At + other->At) * 0.5f;

						for (const float way : { -1.0f, 1.0f })
						{
							const glm::vec3 normal = mine.R[axis] * way;

							for (int side = 0; side < 4; ++side)
							{
								const glm::vec3 theirs = other->R[side / 2 * 2] * (side % 2 ? 1.0f : -1.0f);

								if (glm::dot(normal, theirs) < 0.999f)
								{
									continue;
								}

								for (const float a : mine.Out[axis / 2])
								{
									for (const float b : other->Out[side / 2])
									{
										const float here = glm::dot(normal, mine.At + mine.R[axis] * move - middle) + a;
										gap = std::min(gap, std::abs(here - glm::dot(theirs, other->At - middle) - b));
									}
								}
							}
						}
					}

					if (gap > best)
					{
						best = gap;
						step[axis] = move;
					}

					if (gap > Enough)
					{
						break;
					}
				}
			}

			const glm::vec3 moved = mine.R[0] * step.x + mine.R[2] * step.z + glm::vec3(0, step.y, 0);
			mine.At += moved;
			s.Walls.push_back(std::move(mine));
			return moved;
		}

		constexpr const char* StyleNames[] = { "Glass", "Brick", "Villa", "Timber", "Concrete", "Stone", "Flats" };

		std::string BuildingName(float w, float d, float h, int style, bool front)
		{
			const auto whole = [](float metres) { return std::to_string(static_cast<int>(std::round(metres))); };
			return std::string(StyleNames[style]) + (front ? " Shops " : " Block ") + whole(w) + "x" + whole(d) + "x" + whole(h);
		}

		// The sizes there are, so that a street is made of a few houses that stand in many places.
		constexpr float BlockHeights[] = { 8.0f, 12.0f, 17.0f, 24.0f, 34.0f, 48.0f, 68.0f, 95.0f, 135.0f, 190.0f };
		constexpr glm::vec2 BlockGrounds[2][2] = { { { 15.0f, 14.0f }, { 25.0f, 20.0f } }, { { 19.0f, 21.0f }, { 29.0f, 16.0f } } };

		void SnapBlock(float& w, float& d, float& h)
		{
			const int step = Nearest(BlockHeights, h);
			const auto& grounds = BlockGrounds[step % 2];
			const glm::vec2 ground = std::abs(w - grounds[0].x) < std::abs(w - grounds[1].x) ? grounds[0] : grounds[1];
			w = ground.x;
			d = ground.y;
			h = BlockHeights[step];
		}

		// Those far from the road are larger, and fewer.
		constexpr float FarHeights[] = { 10.0f, 16.0f, 24.0f, 36.0f, 54.0f, 80.0f, 115.0f, 165.0f, 230.0f };
		constexpr glm::vec2 FarGrounds[2] = { { 32.0f, 28.0f }, { 26.0f, 34.0f } };

		RoofSpot Building(PropSink& s, const glm::vec3& plot, float yaw, float w, float d, float h, int style, Roof roof, int roofSwatch, bool front = false)
		{
			// Two of a size are the same house.
			Rng rng(static_cast<std::uint32_t>(style * 7919 + static_cast<int>(w) * 131 + static_cast<int>(d) * 17 + static_cast<int>(h) * 3 + (front ? 1 : 0)));
			UvMesh unusedWalls;
			FlatMesh unusedRest;
			const glm::mat3 r = RotY(yaw);
			float hw = std::max(1.0f, std::round(w / FacadeWindow)) * FacadeWindow * 0.5f;
			float hd = std::max(1.0f, std::round(d / FacadeWindow)) * FacadeWindow * 0.5f;
			const auto stepped = [](float half) { return std::max(std::round(half * 0.78f / FacadeWindow * 2.0f), 2.0f) * FacadeWindow * 0.5f; };
			WallLines lines;
			lines.At = plot;
			lines.R = r;

			for (const int axis : { 0, 1 })
			{
				float half = axis ? hd : hw;
				lines.Out[axis] = { half + 0.15f, half + 0.25f, half + 0.47f, -half - 0.03f };

				for (int k = 0; k < (h > FacadeFloor * 14.0f && roof == Roof::Flat ? 3 : 1); ++k)
				{
					const float cornice = style == 5 ? 0.55f : 0.3f;
					lines.Out[axis].insert(lines.Out[axis].end(), { half, half + (style ? 0.14f : 0.28f), half + cornice, half + 0.04f, half + 0.35f, 0.14f - half, cornice - half }); // The last two: the backs of the ledges.
					half = stepped(half);
				}
			}

			const glm::vec3 base = plot + OwnLine(s, std::move(lines));
			const bool stands = Put(s, BuildingName(w, d, h, style, front), base, yaw);
			UvMesh& u = stands ? unusedWalls : s.Facade(plot);
			FlatMesh& m = stands ? unusedRest : s.Flat(plot);
			const int window0 = rng.Int(0, 7);
			const int stone = style == 5 ? EnvStucco : (style == 0 ? EnvMetalDark : (style == 3 ? EnvRedPaint : EnvConcrete));
			// The plinth meets sloping ground.
			if (!stands)
			{
				const float proud = front ? 0.25f : 0.15f; // Out to the shop fronts.
				Footing(s, base, r, hw + proud, hd + proud, EnvConcreteDark);
			}

			float y = 0.2f;

			if (front)
			{
				FacadeBox(u, base + glm::vec3(0, y, 0), r, hw + 0.25f, hd + 0.25f, FacadeFloor, FacadeShops, rng.Int(0, 3) * 2, rng.Int(0, 7));
				y += FacadeFloor;
				Course(m, base + glm::vec3(0, y, 0), r, hw + 0.25f, hd + 0.25f, 0.22f, 0.16f, stone);
			}

			int floors = std::max(1, static_cast<int>(std::round((h - y) / FacadeFloor)));
			// Tall ones step back as they rise.
			const int blocks = floors > 14 && roof == Roof::Flat ? rng.Int(2, 3) : 1;

			for (int k = 0; k < blocks; ++k)
			{
				const int here = k == blocks - 1 ? floors : static_cast<int>(static_cast<float>(floors) * rng.Range(0.45f, 0.65f));
				const float height = static_cast<float>(here) * FacadeFloor;
				FacadeBox(u, base + glm::vec3(0, y, 0), r, hw, hd, height, style, window0, rng.Int(0, 7));

				if (style != 0)
				{
					// Courses every few floors break up the wall and catch the light.
					for (int f = style == 5 ? 3 : 5; f < here; f += style == 5 ? 5 : 6)
					{
						Course(m, base + glm::vec3(0, y + static_cast<float>(f) * FacadeFloor, 0), r, hw, hd, 0.14f, 0.13f, stone);
					}
				}
				else if (hw > 5.0f)
				{
					// Steel fins up the corners of the glass.
					for (int c = 0; c < 4; ++c)
					{
						m.Box(base + r * glm::vec3(c % 2 ? hw : -hw, 0, c / 2 ? hd : -hd) + glm::vec3(0, y + height * 0.5f, 0), { 0.28f, height * 0.5f, 0.28f }, r, EnvMetal);
					}
				}

				y += height;
				floors -= here;

				if (roof == Roof::Flat)
				{
					const glm::vec3 top = base + glm::vec3(0, y, 0);
					m.Box(top + glm::vec3(0, 0.05f, 0), { hw - 0.05f, 0.08f, hd - 0.05f }, r, roofSwatch);
					// A projecting cornice under the parapet.
					Course(m, top + glm::vec3(0, 0.1f, 0), r, hw, hd, style == 5 ? 0.55f : 0.3f, 0.22f, stone);
					Course(m, top + glm::vec3(0, 0.75f, 0), r, hw - 0.12f, hd - 0.12f, 0.16f, 0.45f, stone);
				}

				if (k < blocks - 1)
				{
					hw = stepped(hw);
					hd = stepped(hd);
				}
			}

			const glm::vec3 top = base + glm::vec3(0, y, 0);

			switch (roof)
			{
			case Roof::Flat:
				RoofPlant(m, top + glm::vec3(0, 0.12f, 0), r, hw, hd, rng);
				break;
			case Roof::Hip:
				m.Box(top + glm::vec3(0, 0.05f, 0), { hw + 0.35f, 0.14f, hd + 0.35f }, r, EnvStucco);
				HipRoof(m, top + glm::vec3(0, 0.18f, 0), hw, hd, std::min(hw, hd) * 0.6f, r, roofSwatch);
				// Chimneys.
				for (int k = rng.Int(1, 2); k > 0; --k)
				{
					const glm::vec3 at = top + r * glm::vec3(rng.Range(-0.5f, 0.5f) * hw, 0, rng.Range(-0.5f, 0.5f) * hd);
					m.Box(at + glm::vec3(0, 1.8f, 0), { 0.4f, 1.8f, 0.4f }, r, EnvStucco);
					m.Box(at + glm::vec3(0, 3.65f, 0), { 0.5f, 0.1f, 0.5f }, r, EnvRoofTerracotta);
				}
				break;
			case Roof::Pagoda:
			{
				// Layered flared eaves, one over the street and one at the top.
				if (floors + static_cast<int>(h / FacadeFloor) > 2)
				{
					HipRoof(m, base + glm::vec3(0, FacadeFloor + 0.1f, 0), hw, hd, 1.1f, r, roofSwatch, 1.3f);
				}

				HipRoof(m, top, hw, hd, std::min(hw, hd) * 0.5f, r, roofSwatch, 1.7f);
				m.Box(top + glm::vec3(0, std::min(hw, hd) * 0.5f + 0.2f, 0), { std::max(hw - hd, 0.3f), 0.28f, std::max(hd - hw, 0.3f) }, r, EnvRoofDark);
				break;
			}
			}

			RoofSpot spot;
			spot.Top = top + glm::vec3(0, 0.15f, 0);
			spot.HalfWidth = hw;
			spot.HalfDepth = hd;
			spot.Height = y;
			spot.Stepped = blocks > 1;
			return spot;
		}

		void Pagoda(PropSink& s, const glm::vec3& base, float yaw, float size, int tiers)
		{
			if (Put(s, "Pagoda", base, yaw, size / 7.0f))
			{
				return;
			}

			FlatMesh& m = s.Flat(base);
			const glm::mat3 r = RotY(yaw);
			float y = 0.0f;
			float half = size;

			Footing(s, base, r, half + 1.5f, half + 1.5f, EnvConcrete, 0.1f);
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

		void Container(PropSink& s, const glm::vec3& p, float yaw, int swatch)
		{
			if (Put(s, "Container " + std::to_string(1 + swatch - EnvContainer0), p, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			const glm::mat3 r = RotY(yaw);
			m.Box(p + glm::vec3(0, 1.3f, 0), { 1.22f, 1.3f, 6.06f }, r, swatch);
			// Corrugation ribs.
			for (int i = -5; i <= 5; ++i)
			{
				m.Box(p + r * glm::vec3(1.25f, 1.3f, static_cast<float>(i) * 1.1f), { 0.03f, 1.2f, 0.12f }, r, swatch);
				m.Box(p + r * glm::vec3(-1.25f, 1.3f, static_cast<float>(i) * 1.1f), { 0.03f, 1.2f, 0.12f }, r, swatch);
			}
		}

		void Crane(PropSink& s, const glm::vec3& p, float yaw, float h)
		{
			if (Put(s, "Crane", p, yaw, h / 28.0f))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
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
			
			for (const float sz : { -5.0f, 5.0f })
			{
				m.Box(p + r * glm::vec3(0, h * 0.75f, sz), { 6.0f, 0.4f, 0.4f }, r, EnvCraneYellow);
			}

			m.Box(p + r * glm::vec3(0, h + 1.8f, -34.0f), { 0.4f, 0.4f, 0.4f }, r, EnvBeacon);
		}

		constexpr float TankShapes[] = { 0.8f, 1.3f, 1.9f, 2.6f }; // How high for its radius.

		void Tank(PropSink& s, const glm::vec3& p, float radius, float h, bool rusty)
		{
			if (Put(s, (rusty ? "Rusty Tank " : "Tank ") + std::to_string(1 + Nearest(TankShapes, h / radius)), p, 0.0f, radius / 9.0f))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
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
				m.Box(p + out * (radius + 0.35f) + glm::vec3(0, h * (0.1f + 0.11f * static_cast<float>(k)), 0), { 0.65f, 0.06f, 0.5f }, RotY(-a), EnvMetalDark);
			}
		}

		void Pumpjack(PropSink& s, const glm::vec3& p, float yaw)
		{
			if (Put(s, "Pumpjack", p, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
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
			// The bearing it rocks on, the crank and its rod, the gearbox.
			m.Cylinder(p + r * glm::vec3(0, 4.15f, 0.4f), r * glm::vec3(1, 0, 0), 0.12f, 0.62f, 8, EnvMetalDark, EnvMetalDark);
			m.Cylinder(p + r * glm::vec3(0, 3.1f, 2.9f), { 0, 1, 0 }, 0.08f, 1.05f, 6, EnvMetal, EnvMetal);
			m.Box(p + r * glm::vec3(0, 0.75f, 2.7f), { 0.4f, 0.35f, 0.6f }, r, EnvMetalDark);
		}

		void FlareStack(PropSink& s, const glm::vec3& p, float h)
		{
			if (Put(s, "Flare Stack", p, 0.0f, h / 38.0f))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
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

		// One face of a printed panel, centred at `c`, seen from `facing`.
		void Printed(UvMesh& u, int cell, const glm::vec3& c, const glm::vec3& facing, float halfWidth, float halfHeight)
		{
			const SignRect rect = SignCell(cell);
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 right = glm::normalize(glm::cross(up, facing)); // The viewer's right, looking at it.
			const glm::vec3 a = c - right * halfWidth - up * halfHeight;
			const glm::vec3 b = c + right * halfWidth - up * halfHeight;
			u.Quad(a, b, b + up * halfHeight * 2.0f, a + up * halfHeight * 2.0f, { rect.Min.x, rect.Max.y }, rect.Max, { rect.Max.x, rect.Min.y }, rect.Min);
		}

		// A hoarding on a steel frame, printed both sides, with a catwalk and lamps.
		void Billboard(PropSink& s, const glm::vec3& p, float yaw, int ad, float height, bool lit)
		{
			if (Put(s, "Billboard " + std::to_string(ad + 1), p + glm::vec3(0, height - 6.0f, 0), yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			UvMesh& u = s.Sign(p);
			const glm::mat3 r = RotY(yaw);
			const float hw = 6.2f;
			const float hh = 3.1f;
			const glm::vec3 centre = p + glm::vec3(0, height + hh, 0);

			for (const float x : { -3.6f, 3.6f })
			{
				m.Cylinder(p + r * glm::vec3(x, height * 0.5f - 0.7f, 0), { 0, 1, 0 }, 0.26f, height * 0.5f + 1.1f, 10, EnvMetalDark, EnvMetalDark);
				m.Box(centre + r * glm::vec3(x, 0, 0), { 0.12f, hh, 0.16f }, r, EnvMetalDark);
			}

			// The frame, the lattice behind it and the walkway.
			m.Box(centre + glm::vec3(0, hh + 0.12f, 0), { hw + 0.24f, 0.12f, 0.3f }, r, EnvMetalDark);
			m.Box(centre - glm::vec3(0, hh + 0.12f, 0), { hw + 0.24f, 0.12f, 0.3f }, r, EnvMetalDark);

			for (const float x : { -1.0f, 1.0f })
			{
				m.Box(centre + r * glm::vec3(x * (hw + 0.12f), 0, 0), { 0.12f, hh, 0.3f }, r, EnvMetalDark);
			}

			for (const float z : { -1.0f, 1.0f })
			{
				Printed(u, ad, centre + r * glm::vec3(0, 0, z * 0.24f), r * glm::vec3(0, 0, z), hw, hh);
				m.Box(centre + r * glm::vec3(0, -hh - 0.27f, z * 0.76f), { hw, 0.05f, 0.5f }, r, EnvMetal);

				for (int k = -2; k <= 2; ++k)
				{
					// Arms of lamps along the foot.
					const glm::vec3 lamp = centre + r * glm::vec3(static_cast<float>(k) * 2.5f, -hh - 0.2f, z * 1.55f);
					m.Box(lamp - r * glm::vec3(0, 0.08f, z * 0.45f), { 0.03f, 0.03f, 0.5f }, r, EnvMetalDark);
					m.Box(lamp, { 0.24f, 0.07f, 0.12f }, r, lit ? EnvLampHead : EnvMetalDark);
				}
			}
		}

		void TelephonePole(FlatMesh& m, const glm::vec3& p, float yaw)
		{
			const glm::mat3 r = RotY(yaw);
			m.Cone(p - glm::vec3(0, 0.5f, 0), { 0, 1, 0 }, 0.17f, 0.12f, 9.6f, 8, EnvWoodDark);
			m.Box(p + glm::vec3(0, 8.4f, 0), { 1.15f, 0.07f, 0.06f }, r, EnvWoodDark);
			m.Box(p + glm::vec3(0, 7.6f, 0), { 0.8f, 0.06f, 0.05f }, r, EnvWoodDark);

			for (const float x : { -1.05f, -0.55f, 0.55f, 1.05f })
			{
				m.Cylinder(p + r * glm::vec3(x, 8.56f, 0), { 0, 1, 0 }, 0.045f, 0.09f, 6, EnvWhitePaint, EnvWhitePaint);
			}

			m.Cylinder(p + r * glm::vec3(0.34f, 7.0f, 0), { 0, 1, 0 }, 0.24f, 0.45f, 12, EnvMetal, EnvMetalDark);
		}

		// Wires sagging from one pole top to the next.
		void Wires(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, const glm::vec3& across, const float* offsets, int count, float sag)
		{
			constexpr int steps = 7;

			for (int w = 0; w < count; ++w)
			{
				glm::vec3 last = a + across * offsets[w];

				for (int k = 1; k <= steps; ++k)
				{
					const float t = static_cast<float>(k) / steps;
					const glm::vec3 next = glm::mix(a, b, t) + across * offsets[w] - glm::vec3(0, sag * 4.0f * t * (1.0f - t), 0);
					const glm::vec3 d = next - last;
					m.Cylinder((last + next) * 0.5f, glm::normalize(d), 0.022f, glm::length(d) * 0.5f, 3, EnvBlackPaint, EnvBlackPaint);
					last = next;
				}
			}
		}

		void Chalet(PropSink& s, const glm::vec3& base, float yaw, bool snow)
		{
			if (Put(s, snow ? "Snowy Chalet" : "Chalet", base, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(base);
			const glm::mat3 r = RotY(yaw);
			Footing(s, base, r, 5.2f, 4.2f, EnvConcrete, 0.1f);
			m.Box(base + glm::vec3(0, 1.2f, 0), { 5.2f, 1.2f, 4.2f }, r, EnvConcrete);
			m.Box(base + glm::vec3(0, 4.13f, 0), { 5.0f, 1.73f, 4.0f }, r, EnvWood); // Up to the roof.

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
			const glm::vec3 down = -up;
			m.Quad(a, b, c, d, EnvWoodDark, &down);

			if (snow)
			{
				s.Light(base + glm::vec3(0, 3.0f, 0), { 1.0f, 0.7f, 0.4f }, 300.0f, 14.0f);
			}
		}

		void Hut(PropSink& s, const glm::vec3& base, float yaw)
		{
			if (Put(s, "Hut", base, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(base);
			const glm::mat3 r = RotY(yaw);

			for (const float sx : { -1.6f, 1.6f })
			{
				for (const float sz : { -1.6f, 1.6f })
				{
					m.Box(base + r * glm::vec3(sx, 0.1f, sz), { 0.1f, 1.5f, 0.1f }, r, EnvWood);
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

		// A box truss across the road carrying the direction signs, or the chequered start board.
		void Gantry(PropSink& sink, const glm::vec3& centre, const glm::vec3& right, float halfSpan, float height, int signSwatch, bool checker)
		{
			FlatMesh& m = sink.Flat(centre);
			const glm::vec3 up(0, 1, 0);
			const glm::mat3 r = Basis(right, up);
			const glm::vec3 ahead = glm::normalize(glm::cross(up, right)); // Toward oncoming eyes: the road runs along -ahead.

			for (const float s : { -1.0f, 1.0f })
			{
				const glm::vec3 foot = centre + right * s * halfSpan;
				m.Box(foot + up * 0.35f, { 0.6f, 0.45f, 0.6f }, r, EnvConcrete);

				for (const float z : { -0.45f, 0.45f })
				{
					m.Cylinder(foot + ahead * z + up * (height * 0.5f + 0.7f), up, 0.16f, height * 0.5f + 0.7f, 10, EnvMetal, EnvMetal);
				}

				for (float y = 1.0f; y < height; y += 1.1f)
				{
					m.Box(foot + up * y, { 0.05f, 0.05f, 0.45f }, r, EnvMetal);
				}
			}

			for (const float y : { 0.0f, 1.3f })
			{
				for (const float z : { -0.45f, 0.45f })
				{
					m.Cylinder(centre + up * (height + y) + ahead * z, right, 0.09f, halfSpan, 8, EnvMetal, EnvMetal);
				}
			}

			const int bays = std::max(4, static_cast<int>(halfSpan * 2.0f / 1.5f));

			for (int k = 0; k < bays; ++k)
			{
				const float x0 = -halfSpan + 2.0f * halfSpan * static_cast<float>(k) / static_cast<float>(bays);
				const float x1 = -halfSpan + 2.0f * halfSpan * static_cast<float>(k + 1) / static_cast<float>(bays);

				for (const float z : { -0.45f, 0.45f })
				{
					Limb(m, centre + right * x0 + ahead * z + up * (height + (k % 2 ? 1.3f : 0.0f)), centre + right * x1 + ahead * z + up * (height + (k % 2 ? 0.0f : 1.3f)), 0.045f, 0.045f, 5, EnvMetal);
				}
			}

			if (checker)
			{
				const float square = 0.6f;
				const int n = static_cast<int>(halfSpan * 2.0f / square);

				for (int i = 0; i < n; ++i)
				{
					for (int row = 0; row < 3; ++row)
					{
						const float x = -halfSpan + square * 0.5f + static_cast<float>(i) * square;
						m.Box(centre + right * x + up * (height - 0.05f + square * static_cast<float>(row)), { square * 0.5f, square * 0.5f, 0.56f }, r,
							(i + row) % 2 == 0 ? EnvBlackPaint : EnvWhitePaint);
					}
				}

				// Banks of lights over the grid.
				for (int k = -3; k <= 3; ++k)
				{
					m.Box(centre + right * (static_cast<float>(k) * halfSpan / 4.0f) + up * (height + 2.1f), { 0.55f, 0.28f, 0.2f }, r, EnvMetalDark);
					m.Box(centre + right * (static_cast<float>(k) * halfSpan / 4.0f) + up * (height + 2.1f) + ahead * 0.22f, { 0.48f, 0.2f, 0.03f }, r, EnvSignLight);
				}
			}
			else
			{
				int k = signSwatch == EnvSignBlue ? 1 : 0;

				for (const float x : { -halfSpan * 0.48f, halfSpan * 0.48f })
				{
					const float half = std::min(3.4f, halfSpan * 0.42f);
					const glm::vec3 at = centre + right * x + up * (height + 0.75f);

					for (const float z : { -1.0f, 1.0f })
					{
						m.Box(at + ahead * z * 0.56f, { half + 0.06f, half * 0.5f + 0.06f, 0.03f }, r, EnvMetalDark);
						Printed(sink.Sign(centre), SignAdCount + k % SignPanelCount, at + ahead * z * 0.61f, ahead * z, half, half * 0.5f);
					}

					k += 2;
				}
			}
		}

		// A board that shows which way the road turns: lit arrows on black. `right` is the driver's
		// right, `turn` 1 to the right, -1 to the left. Two arrows for a sharp one.
		void TurnBoard(FlatMesh& m, const glm::vec3& p, const glm::vec3& facing, float turn, bool sharp, bool inside)
		{
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 right = glm::cross(-facing, up);
			const float low = inside ? 1.5f : 1.25f;
			const float size = inside ? 0.8f : 1.05f;
			const glm::mat3 r = Basis(right, up);
			const float wide = (sharp ? 1.35f : 0.95f) * size;
			const float high = 0.85f * size;
			const glm::vec3 c = p + up * (low + high);

			if (!inside)
			{
				for (const float x : { -0.6f, 0.6f })
				{
					m.Box(p + right * x * wide + up * (low * 0.5f + 0.1f) - facing * 0.08f, { 0.06f, low * 0.5f + 0.4f, 0.06f }, r, EnvMetalDark);
				}
			}

			m.Box(c, { wide, high, 0.06f }, r, EnvBlackPaint);

			for (const float s : { -1.0f, 1.0f })
			{
				m.Box(c + up * s * high + facing * 0.06f, { wide + 0.07f, 0.055f, 0.05f }, r, EnvArrow);
				m.Box(c + right * s * wide + facing * 0.06f, { 0.055f, high - 0.055f, 0.045f }, r, EnvArrow);
			}

			for (int k = sharp ? -1 : 0; k <= (sharp ? 1 : 0); k += 2)
			{
				const glm::vec3 at = c + right * (static_cast<float>(k) * 0.55f * size) + facing * 0.09f;
				const glm::vec3 on = right * turn * size;

				for (const float s : { -1.0f, 1.0f })
				{
					const glm::vec3 out = up * s * 0.66f * size;
					m.Quad(at - on * 0.52f + out, at + on * 0.0f + out, at + on * 0.52f, at + on * 0.0f, EnvArrow, &facing);
				}
			}
		}

		std::string TurnBoardName(float turn, bool sharp, bool inside) { return std::string(sharp ? "Sharp " : "") + (turn > 0.0f ? "Right" : "Left") + (inside ? " Wall" : "") + " Turn Board"; }

		constexpr float Bends[] = { 0.7f, 1.05f, 1.4f, 1.75f }; // Radians.

		std::string BendSignName(float turn, int bend) { return std::string(turn > 0.0f ? "Right" : "Left") + " Bend Sign " + std::to_string(bend + 1); }

		// The sign ahead of a bend: one big arrow that bends as the road does.
		void BendSign(FlatMesh& m, const glm::vec3& p, const glm::vec3& facing, float turn, float bend)
		{
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 right = glm::cross(-facing, up);
			const glm::mat3 r = Basis(right, up);
			constexpr float Half = 1.45f;
			const glm::vec3 c = p + up * 4.0f;

			for (const float x : { -0.8f, 0.8f })
			{
				m.Box(p + right * x + up * 1.4f - facing * 0.1f, { 0.08f, 2.6f, 0.08f }, r, EnvMetalDark);
			}

			m.Box(c, { Half, Half, 0.07f }, r, EnvBlackPaint);

			for (const float s : { -1.0f, 1.0f })
			{
				m.Box(c + up * s * Half + facing * 0.07f, { Half + 0.08f, 0.07f, 0.055f }, r, EnvArrow);
				m.Box(c + right * s * Half + facing * 0.07f, { 0.07f, Half - 0.07f, 0.05f }, r, EnvArrow);
			}

			// Its line: straight up, then round about as much as the road turns.
			const float radius = 0.82f;
			const auto line = [&](float t, float side) // t 0..1; side -1..1 across it.
			{
				glm::vec2 at(-0.55f, -1.1f);
				glm::vec2 ahead(0.0f, 1.0f);

				if (t < 0.4f)
				{
					at.y += 0.95f * t / 0.4f;
				}
				else
				{
					const float a = bend * (t - 0.4f) / 0.6f;
					at += glm::vec2(radius * (1.0f - std::cos(a)), 0.95f + radius * std::sin(a));
					ahead = { std::sin(a), std::cos(a) };
				}

				at += glm::vec2(ahead.y, -ahead.x) * side;
				return c + facing * 0.105f + right * turn * at.x + up * at.y;
			};
			constexpr int Steps = 10;

			for (int k = 0; k < Steps; ++k)
			{
				const float t0 = static_cast<float>(k) / Steps;
				const float t1 = static_cast<float>(k + 1) / Steps;
				m.Quad(line(t0, -0.2f), line(t1, -0.2f), line(t1, 0.2f), line(t0, 0.2f), EnvArrow, &facing);
			}

			const glm::vec3 tip = line(1.0f, 0.0f) + (line(1.0f, 0.0f) - line(0.95f, 0.0f)) * (0.62f / std::max(glm::length(line(1.0f, 0.0f) - line(0.95f, 0.0f)), 1e-3f));
			m.Tri(line(1.0f, -0.5f), tip, line(1.0f, 0.5f), EnvArrow, &facing);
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
		const glm::vec3 up(0, 1, 0);
		m.Cylinder(base + up * 0.5f, up, 0.17f, 0.6f, 10, EnvMetalDark, EnvMetalDark);
		m.Cone(base + up * 1.0f, up, 0.12f, 0.075f, height - 2.0f, 10, EnvMetalDark);

		// The arm sweeps up and over.
		glm::vec3 last = base + up * (height - 1.0f);

		for (int k = 1; k <= 6; ++k)
		{
			const float a = static_cast<float>(k) / 6.0f * glm::half_pi<float>();
			const glm::vec3 next = base + r * glm::vec3(0, height - 1.0f + std::sin(a) * 1.05f, -(1.0f - std::cos(a)) * 1.7f);
			const glm::vec3 d = next - last;
			m.Cylinder((last + next) * 0.5f, glm::normalize(d), 0.06f, glm::length(d) * 0.5f + 0.02f, 8, EnvMetalDark, EnvMetalDark);
			last = next;
		}

		const glm::vec3 head = last + r * glm::vec3(0, 0.02f, -0.4f);
		m.Box(head, { 0.17f, 0.07f, 0.48f }, r, EnvMetalDark);
		m.Box(head - up * 0.08f, { 0.13f, 0.02f, 0.36f }, r, headSwatch);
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
				return { { 0.68f, 0.46f, 0.32f }, 0.9f, 0.0f, {} };
			if (k == Scenery::Italian)
				return { { 0.78f, 0.72f, 0.6f }, 0.85f, 0.0f, {} };
			return { { 0.5f, 0.49f, 0.47f }, 0.9f, 0.0f, {} };
		case EnvRockDark:
			return { k == Scenery::Canyon ? glm::vec3(0.45f, 0.29f, 0.2f) : glm::vec3(0.3f, 0.3f, 0.3f), 0.9f, 0.0f, {} };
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
			return { { 0.56f, 0.37f, 0.26f }, 0.85f, 0.25f, {} };
		case EnvRustDark:
			return { { 0.36f, 0.23f, 0.17f }, 0.9f, 0.25f, {} };
		case EnvConcrete:
			return { { 0.58f, 0.57f, 0.54f }, rough, 0.0f, {} };
		case EnvConcreteDark:
			return { { 0.32f, 0.32f, 0.31f }, rough, 0.0f, {} };
		case EnvContainer0:
			return { { 0.6f, 0.23f, 0.18f }, 0.6f, 0.2f, {} };
		case EnvContainer1:
			return { { 0.17f, 0.31f, 0.5f }, 0.6f, 0.2f, {} };
		case EnvContainer2:
			return { { 0.23f, 0.42f, 0.29f }, 0.6f, 0.2f, {} };
		case EnvContainer3:
			return { { 0.77f, 0.53f, 0.22f }, 0.6f, 0.2f, {} };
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
		case EnvGround:
			return { k == Scenery::Canyon ? glm::vec3(0.8f, 0.58f, 0.3f) : k == Scenery::Alpine ? theme.Ground : glm::mix(theme.Ground, glm::vec3(0.24f, 0.25f, 0.13f), 0.65f), 0.95f, 0.0f, {} };
		case EnvSharkSkin:
			return { { 0.31f, 0.36f, 0.41f }, 0.3f, 0.0f, {} };
		case EnvSharkDark:
			return { { 0.16f, 0.19f, 0.22f }, 0.32f, 0.0f, {} };
		case EnvSharkBelly:
			return { { 0.84f, 0.85f, 0.83f }, 0.34f, 0.0f, {} };
		case EnvFlesh:
			return { { 0.62f, 0.2f, 0.19f }, 0.28f, 0.0f, {} };
		case EnvTooth:
			return { { 0.94f, 0.92f, 0.84f }, 0.22f, 0.0f, {} };
		case EnvKraken:
			return { { 0.55f, 0.1f, 0.075f }, 0.24f, 0.0f, {} };
		case EnvKrakenDark:
			return { { 0.29f, 0.045f, 0.05f }, 0.26f, 0.0f, {} };
		case EnvAeroWhite:
			return { { 0.9f, 0.91f, 0.92f }, 0.24f, 0.0f, {} };
		case EnvAeroGrey:
			return { { 0.5f, 0.53f, 0.56f }, 0.34f, 0.1f, {} };
		case EnvAeroRed:
			return { { 0.68f, 0.03f, 0.035f }, 0.22f, 0.0f, {} };
		case EnvAsphalt:
			return { { 0.13f, 0.13f, 0.135f }, 0.88f, 0.0f, {} };
		case EnvEarth:
			return { glm::mix(theme.Ground, glm::vec3(0.45f, 0.35f, 0.24f), 0.75f), 0.95f, 0.0f, {} };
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
		case EnvArrow:
			return { { 1.0f, 0.78f, 0.05f }, 0.35f, 0.0f, theme.Night ? glm::vec3(1.0f, 0.62f, 0.04f) : glm::vec3(0.62f, 0.42f, 0.02f) };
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
			case EnvAeroWhite:
			case EnvAeroGrey:
			case EnvAeroRed:
			case EnvTooth:
				return Grain::Lacquer;
			case EnvAsphalt:
				return Grain::Concrete;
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

			bool OnPlot(const glm::vec3& p, float room) const
			{
				return std::any_of(S.Plots.begin(), S.Plots.end(),
					[&](const PropSink::Plot& plot)
					{
						const glm::vec3 local = glm::transpose(RotY(plot.Yaw)) * (p - plot.At);
						return std::abs(local.x) < plot.Half.x + room && std::abs(local.z) < plot.Half.y + room;
					});
			}

			bool Clear(const glm::vec3& p, float radius) const { return S.Clear(p, radius) && !OnPlot(p, std::min(radius, 1.0f)); }

			// For what stands right behind the barrier: at least `gap` from every road, and out of the
			// mouths of the shortcuts, which are wider than the road they leave.
			bool Off(const glm::vec3& p, float gap) const
			{
				if (!S.Clear(p, gap - 3.0f) || OnPlot(p, 0.0f))
				{
					return false;
				}

				return ClearOfShortcuts(p, gap);
			}

			bool ClearOfShortcuts(const glm::vec3& p, float gap) const
			{
				for (int q = 1; q < T.GetRoadCount(); ++q)
				{
					const auto& samples = T.GetPath(q).Samples;
					const TrackLocation on = T.LocateOnPath(q, p, 0, static_cast<int>(samples.size()));

					if (on.Valid && std::abs(on.Lateral) < samples[static_cast<std::size_t>(on.Index)].HalfWidth + gap)
					{
						return false;
					}
				}

				return true;
			}

			// Whether cars fly over the road here: nothing may hang over it.
			bool Flown(const TrackSample& s) const
			{
				for (const Track* other : S.Others)
				{
					for (int q = 0; q < other->GetPathCount(); ++q)
					{
						const TrackLocation on = other->LocateNear(q, s.Position);

						if (on.Valid && std::abs(on.Lateral) < 12.0f && other->FlightHeight(q, on.Along) > 0.0f)
						{
							return true;
						}
					}
				}

				for (int q = 0; q < T.GetPathCount(); ++q)
				{
					const auto& samples = T.GetPath(q).Samples;

					if (&s >= samples.data() && &s < samples.data() + samples.size())
					{
						return T.FlightHeight(q, s.Distance) > 0.0f;
					}
				}

				return false;
			}

			// Posts on both sides of the road at a sample, `span` from its middle, clear of the others.
			bool Spans(const TrackSample& s, float span) const
			{
				const glm::vec3 right = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * span;
				return !Flown(s) && !(s.Flags & (TrackTunnel | TrackBridge | TrackNoWallLeft | TrackNoWallRight)) && Off(s.Position + right, 1.9f) && Off(s.Position - right, 1.9f);
			}

			// Of what stands already: rows of buildings on the inside of a bend crowd together, and the
			// outer rows must not sink into the inner ones.
			bool Free(const glm::vec3& p, float radius) const
			{
				for (const glm::vec3& t : S.Taken)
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

			void Take(const glm::vec3& p, float radius) { S.Taken.push_back({ p.x, p.z, radius }); }

			// What the course file says stands here (shortcuts have no zones).
			ZoneKind Zone(const TrackPath& path, const TrackSample& s, float side) const
			{
				return path.Closed ? ZoneAt(T.GetDesign(), T.CornerAt(s.Distance), side) : ZoneKind::None;
			}

			// What a works makes along here.
			District DistrictOf(const TrackPath& path, const TrackSample& s) const { return DistrictAt(s.Distance, path.Closed ? T.Main().Length : path.Length); }

			// Room for a w x d rectangle: all of it clear of the roads, the water and other plots, and
			// the ground under it no steeper than `drop` from corner to corner. Then p stands on its highest
			// point; the footing makes up the rest.
			bool Site(glm::vec3& p, float yaw, float hw, float hd, float drop) const
			{
				const glm::mat3 r = RotY(yaw);
				float low = 1e9f;
				float high = -1e9f;

				for (const float x : { -1.0f, -0.33f, 0.33f, 1.0f })
				{
					for (const float z : { -1.0f, -0.33f, 0.33f, 1.0f })
					{
						const glm::vec3 q = p + r * glm::vec3(x * hw, 0, z * hd);

						if (!S.Clear(q, 0.5f) || OnPlot(q, 0.5f))
						{
							return false;
						}

						const float ground = S.Ground(q.x, q.z);
						low = std::min(low, ground);
						high = std::max(high, ground);
					}
				}

				p.y = high;
				return high - low <= drop;
			}
		};

		// Room for a hoarding `hw` metres to each side of p, its foot at `height` above it: the land stays
		// well under all of it, and nothing already standing reaches into it.
		bool BoardFits(const Placer& P, const glm::vec3& p, float yaw, float hw, float height)
		{
			const glm::mat3 r = RotY(yaw);

			for (const float x : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
			{
				for (const float z : { -2.5f, 0.0f, 2.5f })
				{
					const glm::vec3 q = p + r * glm::vec3(x * (hw + 1.0f), 0.0f, z);

					if (P.S.Ground(q.x, q.z) > p.y + height - 1.0f || !P.Free(q, 1.0f))
					{
						return false;
					}
				}
			}

			return true;
		}

		// Side streets leave the main road at the same places through every row of buildings.
		constexpr float StreetEvery = 124.0f;
		constexpr float StreetWidth = 15.0f;

		bool HasStreets(Scenery kind)
		{
			return kind == Scenery::City || kind == Scenery::Eastern || kind == Scenery::Italian || kind == Scenery::Tropical || kind == Scenery::Freeway;
		}

		// A moving picture on lamps, framed, on arms from whatever is behind it.
		void ScreenOn(PropSink& s, const glm::vec3& centre, const glm::vec3& facing, float hw, float hh, int cell)
		{
			const SignRect rect = ScreenCell(cell % ScreenCount);
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 right = glm::normalize(glm::cross(up, facing));
			const glm::vec3 c = centre + facing * 0.32f;
			const glm::vec3 a = c - right * hw - up * hh;
			const glm::vec3 b = c + right * hw - up * hh;
			s.Screen(centre).Quad(a, b, b + up * hh * 2.0f, a + up * hh * 2.0f, { rect.Min.x, rect.Max.y }, rect.Max, { rect.Max.x, rect.Min.y }, rect.Min);
			s.Flat(centre).Box(centre, { hw + 0.3f, hh + 0.3f, 0.28f }, Basis(right, up), EnvBlackPaint);
		}

		// Free standing, on a mast, a picture to each side.
		void ScreenMast(PropSink& s, const glm::vec3& p, float yaw, int cell, float height, float half)
		{
			if (Put(s, "Screen Mast " + std::to_string(1 + cell % ScreenCount), p, yaw, half / 6.0f))
			{
				return;
			}

			const glm::mat3 r = RotY(yaw);
			FlatMesh& m = s.Flat(p);
			m.Cylinder(p + glm::vec3(0, height * 0.5f - 0.5f, 0), { 0, 1, 0 }, 0.55f, height * 0.5f + 0.5f, 12, EnvMetalDark, EnvMetalDark);
			const glm::vec3 centre = p + glm::vec3(0, height + half * 0.5f, 0);

			for (const float z : { -1.0f, 1.0f })
			{
				ScreenOn(s, centre + r * glm::vec3(0, 0, z * 0.45f), r * glm::vec3(0, 0, z), half, half * 0.5f, cell);
			}

			const int neon = cell % 2 ? EnvNeonPink : EnvNeonCyan;

			for (const float y : { -1.0f, 1.0f })
			{
				m.Box(centre + glm::vec3(0, y * (half * 0.5f + 0.42f), 0), { half + 0.4f, 0.07f, 0.8f }, r, neon);
			}

			s.Light(centre + r * glm::vec3(0, -half * 0.4f, -3.0f), cell % 2 ? glm::vec3(1.0f, 0.3f, 0.7f) : glm::vec3(0.3f, 0.8f, 1.0f), 1200.0f, 28.0f);
		}

		// A row of houses along the road.
		struct BuildingRow
		{
			float Setback;
			float MinH;
			float MaxH;
			float Density;
			std::vector<int> Styles;
			Roof Top = Roof::Flat;
			int Swatch = EnvRoofDark;
		};

		std::vector<BuildingRow> RowsFor(Scenery kind)
		{
			switch (kind)
			{
			case Scenery::City:
				return { { 9.0f, 22.0f, 62.0f, 0.95f, { 0, 4, 5, 1, 6, 5 } }, { 36.0f, 40.0f, 110.0f, 0.85f, { 0, 4, 5, 1, 6, 5 } }, { 66.0f, 50.0f, 150.0f, 0.75f, { 0, 4, 5, 1 } }, { 100.0f, 60.0f, 180.0f, 0.55f, { 0, 4, 5 } } };
			case Scenery::Harbor: // Warehouses behind.
				return { { 14.0f, 9.0f, 16.0f, 0.95f, { 1, 4, 1 } }, { 42.0f, 12.0f, 30.0f, 0.8f, { 1, 4, 1 } }, { 72.0f, 14.0f, 36.0f, 0.55f, { 1, 4, 1 } } };
			case Scenery::Eastern:
				return { { 7.0f, 8.0f, 16.0f, 1.0f, { 3, 3, 3, 6 }, Roof::Pagoda, EnvRoofGreen }, { 30.0f, 14.0f, 40.0f, 0.8f, { 6, 4, 0 } }, { 58.0f, 20.0f, 60.0f, 0.65f, { 6, 4, 0 } }, { 90.0f, 30.0f, 90.0f, 0.45f, { 6, 4, 0 } } };
			case Scenery::Tropical:
				return { { 30.0f, 12.0f, 28.0f, 0.8f, { 2 }, Roof::Hip, EnvRoofTerracotta }, { 62.0f, 14.0f, 36.0f, 0.6f, { 2 }, Roof::Hip, EnvRoofTerracotta }, { 94.0f, 18.0f, 48.0f, 0.4f, { 2 }, Roof::Hip, EnvRoofTerracotta } };
			case Scenery::Refinery:
				return { { 100.0f, 12.0f, 26.0f, 0.35f, { 1 }, Roof::Flat, EnvRustDark } };
			case Scenery::Italian:
				return { { 16.0f, 7.0f, 12.0f, 0.85f, { 2 }, Roof::Hip, EnvRoofTerracotta }, { 44.0f, 8.0f, 16.0f, 0.65f, { 2 }, Roof::Hip, EnvRoofTerracotta }, { 74.0f, 8.0f, 18.0f, 0.45f, { 2 }, Roof::Hip, EnvRoofTerracotta } };
			case Scenery::Freeway:
				return { { 40.0f, 15.0f, 45.0f, 0.8f, { 0, 4, 5, 6 } }, { 85.0f, 25.0f, 80.0f, 0.65f, { 0, 4, 5, 6 } }, { 130.0f, 30.0f, 110.0f, 0.5f, { 0, 4, 5, 6 } } };
			default:
				return {};
			}
		}

		// The row on the street opens onto it with shops.
		bool HasShops(Scenery kind, const BuildingRow& row) { return row.Setback < 20.0f && (kind == Scenery::City || kind == Scenery::Eastern || kind == Scenery::Italian); }

		// The plant of a works (SceneryLife.h), each a model of its own.
		void ScrapStack(PropSink& s, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			if (!Put(s, "Scrap Stack " + std::to_string(1 + pick % 6u), p, yaw))
			{
				TakedownRush::ScrapStack(s.Flat(p), p, yaw, pick % 6u);
			}
		}

		void CoalHeap(PropSink& s, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			if (!Put(s, "Coal Heap " + std::to_string(1 + pick % 3u), p, yaw))
			{
				TakedownRush::CoalHeap(s.Flat(p), p, yaw, pick % 3u);
			}
		}

		void CoolingTower(PropSink& s, const glm::vec3& p, float radius, float height)
		{
			if (!Put(s, "Cooling Tower", p, 0.0f, height / 43.0f))
			{
				TakedownRush::CoolingTower(s.Flat(p), p, radius, height);
			}
		}

		void Pylon(PropSink& s, const glm::vec3& p, float yaw, float height)
		{
			if (!Put(s, "Pylon", p, yaw, height / 34.0f))
			{
				TakedownRush::Pylon(s.Flat(p), p, yaw, height);
			}
		}

		// Half its width and depth, and its height.
		constexpr glm::vec3 FactorySizes[] = { { 9.0f, 7.5f, 8.0f }, { 9.5f, 9.5f, 12.0f }, { 11.0f, 10.0f, 9.5f }, { 11.5f, 7.0f, 14.0f }, { 13.0f, 8.5f, 8.5f }, { 13.5f, 10.5f, 13.0f }, { 15.5f, 7.5f, 11.0f }, { 16.5f, 9.5f, 16.0f } };

		void Factory(PropSink& s, const glm::vec3& p, float yaw, std::size_t size)
		{
			if (!Put(s, "Factory " + std::to_string(size + 1), p, yaw))
			{
				const glm::vec3& half = FactorySizes[size];
				TakedownRush::Factory(s.Flat(p), p, yaw, half.x, half.y, half.z, static_cast<std::uint32_t>(size) * 7919u + 3u);
			}
		}

		void Foundry(PropSink& s, const glm::vec3& p, float yaw)
		{
			if (!Put(s, "Foundry", p, yaw))
			{
				TakedownRush::FoundryHall(s, p, yaw);
			}
		}

		void ScrapCrane(PropSink& s, const glm::vec3& p, float yaw)
		{
			if (!Put(s, "Magnet Crane", p, yaw))
			{
				TakedownRush::MagnetCrane(s, p, yaw);
			}
		}

		void Buildings(Placer& P, const TrackPath& path, float side, const BuildingRow& row)
		{
			const float setback = row.Setback;
			const float density = row.Density;
			const Roof roof = row.Top;
			float next = P.R.Range(0.0f, 20.0f);
			const Scenery kind = P.T.GetTheme().Kind;
			const bool street = HasShops(kind, row);

			while (next < path.Length - 10.0f)
			{
				const int index = std::clamp(static_cast<int>(next / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
				const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];
				const float room = P.R.Range(12.0f, 30.0f);
				float w = room;
				float d = P.R.Range(12.0f, 24.0f);
				const ZoneKind zone = P.Zone(path, s, side);
				const bool plaza = zone == ZoneKind::Plaza;
				const bool town = kind == Scenery::City || kind == Scenery::Eastern || kind == Scenery::Freeway;
				float chance = density;

				switch (zone)
				{
				case ZoneKind::Open:
				case ZoneKind::Cliff:
				case ZoneKind::Woods:
					chance = 0.0f;
					break;
				case ZoneKind::Park:
					chance = setback < 60.0f ? 0.0f : density;
					break;
				case ZoneKind::Dense:
				case ZoneKind::Plaza:
				case ZoneKind::Village:
					chance = std::min(1.0f, density * 1.3f);
					break;
				case ZoneKind::Works:
					chance = kind == Scenery::Harbor || kind == Scenery::Refinery ? density * 0.4f : 0.0f;
					break;
				default:
					// In the country houses keep to the villages.
					chance = kind == Scenery::Tropical ? density * 0.3f : kind == Scenery::Italian ? density * 0.16f : density;
					break;
				}

				if (path.Closed && HasStreets(kind) && setback < 90.0f)
				{
					const float phase = std::fmod(s.Distance, StreetEvery);
					const float from = std::min(phase, StreetEvery - phase);
					chance = from < w * 0.5f + StreetWidth * 0.5f ? 0.0f : chance;
				}

				if ((s.Flags & (TrackTunnel | TrackBridge)) == 0 && P.R.Chance(chance))
				{
					float h = P.R.Range(row.MinH, row.MaxH) * (P.R.Chance(0.15f) ? 1.6f : 1.0f) * ((zone == ZoneKind::Dense || plaza) && town ? 1.45f : 1.0f);
					SnapBlock(w, d, h);
					glm::vec3 p = P.Beside(s, side, setback + d * 0.5f);
					const float radius = std::sqrt(w * w + d * d) * 0.5f;

					if (P.Free(p, radius * 0.8f) && P.Site(p, YawOf(s.Forward) + glm::half_pi<float>(), w * 0.5f + 1.0f, d * 0.5f + 1.0f, town || kind == Scenery::Harbor ? 4.0f : 5.5f))
					{
						P.Take(p, radius * 0.8f);
						const int style = row.Styles[static_cast<std::size_t>(P.R.Int(0, static_cast<int>(row.Styles.size()) - 1))];
						RoofSpot top = Building(P.S, p, YawOf(s.Forward) + glm::half_pi<float>(), w, d, h, style, roof, row.Swatch, street);
						++P.Counts.Props;
						const glm::vec3 out = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side;
						const glm::vec3 along = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
						const glm::vec3 face = p - out * (d * 0.5f + 0.4f);

						if (roof == Roof::Flat)
						{
							// Its own x axis runs away from the road.
							top.Out = -out;
							top.Along = along;
							std::swap(top.HalfWidth, top.HalfDepth);
							top.Front = setback < 20.0f;
							P.S.Roofs.push_back(top);
						}

						const bool screens = setback < 20.0f && (kind == Scenery::City || kind == Scenery::Eastern) && P.R.Chance(plaza ? 0.95f : zone == ZoneKind::Dense ? 0.35f : 0.12f);

						if (screens)
						{
							// The front of the block is one big moving picture, and neon round its edge.
							const float half = std::min(w * 0.42f, plaza ? 9.5f : 6.5f);
							const float up = std::max(half * 0.5f + 5.6f, std::min(h * 0.5f, 15.0f));
							const glm::vec3 at = p - out * (d * 0.5f + 1.1f) + glm::vec3(0, up, 0);
							const int cell = P.R.Int(0, ScreenCount - 1);
							ScreenOn(P.S, at, -out, half, half * 0.5f, cell);
							const int neon = EnvNeonPink + P.R.Int(0, 2);

							for (const float e : { -1.0f, 1.0f })
							{
								P.S.Flat(p).Box(at - out * 0.1f + along * e * (half + 0.5f), { 0.09f, half * 0.5f + 0.6f, 0.09f }, glm::mat3(1.0f), neon);
								P.S.Flat(p).Box(at - out * 0.1f + glm::vec3(0, e * (half * 0.5f + 0.55f), 0), { half + 0.6f, 0.09f, 0.09f }, Basis(along, glm::vec3(0, 1, 0)), neon);
							}

							P.S.Light(at - out * 5.0f, cell % 2 ? glm::vec3(1.0f, 0.35f, 0.7f) : glm::vec3(0.35f, 0.75f, 1.0f), 900.0f, 26.0f);
						}
						else if (setback < 20.0f && kind == Scenery::City && P.R.Chance(0.3f))
						{
							// A big advert on the wall over the street.
							const float half = std::min(w * 0.32f, 6.0f);
							const glm::vec3 at = p - out * (d * 0.5f + 1.7f) + glm::vec3(0, std::min(h * 0.45f, 13.0f), 0);
							Printed(P.S.Sign(p), P.R.Int(0, SignAdCount - 1), at - out * 0.12f, -out, half, half * 0.5f);
							P.S.Flat(p).Box(at + out * 0.4f, { half + 0.12f, half * 0.5f + 0.12f, 0.5f }, Basis(along, glm::vec3(0, 1, 0)), EnvMetalDark);
						}

						// Neon signs hung out over the night streets.
						if ((style == 3 || kind == Scenery::Eastern || ((plaza || zone == ZoneKind::Dense) && kind == Scenery::City)) && setback < 20.0f && P.R.Chance(0.75f))
						{
							FlatMesh& m = P.S.Flat(p);
							const glm::mat3 r = RotY(YawOf(s.Forward));
							const int neon = EnvNeonPink + P.R.Int(0, 2);
							const glm::vec3 at = face - out * 0.5f + along * P.R.Range(-w * 0.3f, w * 0.3f) + glm::vec3(0, std::min(h * 0.6f, 7.0f), 0);
							m.Box(at, { 0.62f, 1.9f, 0.14f }, r, EnvBlackPaint);

							for (const float z : { -1.0f, 1.0f })
							{
								for (int k = 0; k < 4; ++k)
								{
									// Four characters, each a few strokes of tube.
									const glm::vec3 c = at + glm::vec3(0, 1.38f - 0.92f * static_cast<float>(k), 0) + r * glm::vec3(0, 0, z * 0.17f);
									const int code = P.R.Int(1, 15);

									for (int b = 0; b < 4; ++b)
									{
										if (code >> b & 1 || b == 0)
										{
											m.Box(c + glm::vec3(0, 0.28f - 0.19f * static_cast<float>(b), 0), { 0.3f, 0.025f, 0.02f }, r, neon);
										}
									}

									m.Box(c + r * glm::vec3(P.R.Range(-0.2f, 0.2f), 0, 0), { 0.025f, 0.33f, 0.02f }, r, neon);
								}
							}
						}
					}
				}

				next += room + P.R.Range(1.0f, 6.0f);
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

		constexpr std::uint32_t PlaceModels = 2; // Of each.

		// "Big Wheel 1".
		std::string PlaceName(const LocalPlace& place, std::uint32_t pick)
		{
			std::string name = place.Name;

			for (std::size_t k = 0; k < name.size(); ++k)
			{
				name[k] = k == 0 || name[k - 1] == ' ' ? static_cast<char>(name[k] - 'a' + 'A') : name[k];
			}

			return name + " " + std::to_string(pick + 1);
		}

		// What people do in these parts: one place after another, on both sides, with room between.
		void LocalPlaces(Placer& P, const TrackPath& path)
		{
			const auto places = LocalPlacesOf(P.T.GetTheme().Kind);

			if (places.empty())
			{
				return;
			}

			constexpr float Every = 165.0f;
			std::size_t next = 0;

			for (float d = 60.0f; d < path.Length - 40.0f; d += Every)
			{
				const float side = static_cast<int>(d / Every) % 2 ? 1.0f : -1.0f;
				bool done = false;

				// The next one in turn, else whichever fits, a little up or down the road, either side.
				// Level ground first.
				for (std::size_t k = 0; k < places.size() * 4 && !done; ++k)
				{
					const LocalPlace& place = places[(next + k) % places.size()];
					const float on = (k / places.size()) % 2 == 0 ? side : -side;
					const float drop = k < places.size() * 2 ? 1.1f : 2.6f;

					for (const float slip : { 0.0f, 22.0f, -22.0f, 44.0f, -44.0f })
					{
						const TrackSample& s = path.Samples[static_cast<std::size_t>(std::clamp(static_cast<int>((d + slip) / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1))];
						const ZoneKind zone = P.Zone(path, s, on);

						if ((s.Flags & (TrackTunnel | TrackBridge | TrackNoWallLeft | TrackNoWallRight)) || zone == ZoneKind::Open || zone == ZoneKind::Cliff)
						{
							continue;
						}

						glm::vec3 p = P.Beside(s, on, place.Back + place.HalfDepth);
						const float yaw = YawOf(glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * -on);
						const float radius = std::max(place.HalfWidth, place.HalfDepth) + 1.0f;

						if (!P.Free(p, radius) || !P.Site(p, yaw, place.HalfWidth, place.HalfDepth, drop))
						{
							continue;
						}

						P.Take(p, radius);
						P.S.Plots.push_back({ p, { place.HalfWidth, place.HalfDepth }, yaw });

						if (const auto pick = static_cast<std::uint32_t>(P.R.Int(0, 99999)) % PlaceModels; !Put(P.S, PlaceName(place, pick), p, yaw))
						{
							place.Build(P.S, p, yaw, pick);
						}

						P.S.Places.emplace_back(p, yaw);
						++P.Counts.Props;
						next = (next + k + 1) % places.size();
						done = true;
						break;
					}
				}
			}
		}

		void SideLamp(PropSink& s, const glm::vec3& p, float yaw, int head)
		{
			if (!Put(s, "Side Street Lamp", p, yaw))
			{
				PropLamp(s.Flat(p), p, yaw, 7.5f, head);
			}
		}

		void SideStreets(Placer& P, const TrackPath& path)
		{
			const glm::vec3 up(0, 1, 0);

			for (float d = StreetEvery; d < path.Length - 60.0f; d += StreetEvery)
			{
				const TrackSample& s = path.Samples[static_cast<std::size_t>(std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1))];

				for (const float side : { -1.0f, 1.0f })
				{
					const ZoneKind zone = P.Zone(path, s, side);

					if ((s.Flags & (TrackTunnel | TrackBridge | TrackNoWallLeft | TrackNoWallRight)) || zone == ZoneKind::Open || zone == ZoneKind::Cliff || zone == ZoneKind::Park || zone == ZoneKind::Woods || zone == ZoneKind::Works)
					{
						continue;
					}

					const glm::vec3 out = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side;
					const glm::vec3 along = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
					const glm::mat3 r = Basis(along, up);
					const auto row = [&](float distance)
					{
						const glm::vec3 c = s.Position + out * (s.HalfWidth + distance);
						const float a = P.S.Ground(c.x - along.x * 4.4f, c.z - along.z * 4.4f);
						const float b = P.S.Ground(c.x + along.x * 4.4f, c.z + along.z * 4.4f);
						return glm::vec3(c.x, std::max({ a, b, P.S.Ground(c.x, c.z) }) + 0.12f, c.z);
					};

					for (float x = 3.0f; x < 100.0f; x += 4.0f)
					{
						const glm::vec3 a = row(x);
						const glm::vec3 b = row(x + 4.0f);

						if (!P.S.Clear((a + b) * 0.5f, 3.5f) || !P.Free(b, 4.4f) || std::abs(b.y - a.y) > 1.4f)
						{
							break;
						}

						FlatMesh& m = P.S.Flat(a);
						const glm::vec3 w = along * 4.4f;
						m.Quad(a - w, b - w, b + w, a + w, EnvRoofDark, &up);
						const glm::vec3 lift = up * 0.02f;

						if (static_cast<int>(x / 4.0f) % 2 == 0)
						{
							const glm::vec3 line = along * 0.09f;
							m.Quad(a - line + lift, b - line + lift, b + line + lift, a + line + lift, EnvWhitePaint, &up);
						}

						for (const float e : { -1.0f, 1.0f })
						{
							// Kerbs, and cars left along them.
							m.Box((a + b) * 0.5f + along * e * 4.65f, { 0.22f, 0.3f, 2.02f }, r, EnvConcrete);
						}

						const int step = static_cast<int>(x / 4.0f);

						if (step % 3 == 1 && P.R.Chance(0.7f) && P.S.Parked)
						{
							const float e = P.R.Chance(0.5f) ? 1.0f : -1.0f;
							P.S.Parked((a + b) * 0.5f + along * e * 3.2f, YawOf(out * e));
						}

						if (step % 6 == 3)
						{
							const float e = step % 12 == 3 ? 1.0f : -1.0f;
							const glm::vec3 foot = (a + b) * 0.5f + along * e * 5.6f;
							SideLamp(P.S, foot, YawOf(along * -e), P.T.GetTheme().Kind == Scenery::Eastern ? EnvSodium : EnvLampHead);
						}

						if (step == 24)
						{
							// Something bright at the far end.
							ScreenMast(P.S, b + out * 6.0f, YawOf(-out), P.R.Int(0, ScreenCount - 1), 6.5f, 4.6f);
						}
					}

					P.Counts.Props += 4;
				}
			}
		}

		void Bench(PropSink& s, const glm::vec3& p, float yaw)
		{
			if (Put(s, "Bench", p, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			const glm::mat3 r = RotY(yaw);
			const glm::vec3 up(0, 1, 0);
			m.Box(p + up * 0.45f, { 1.0f, 0.05f, 0.25f }, r, EnvWood);
			m.Box(p + up * 0.8f + r * glm::vec3(0, 0, 0.27f), { 1.0f, 0.25f, 0.04f }, r, EnvWood);
			m.Box(p + up * 0.2f, { 0.8f, 0.24f, 0.18f }, r, EnvMetalDark);
		}

		// Lawns, paths, ponds of flowers and benches under big trees.
		void Parks(Placer& P, const TrackPath& path)
		{
			Along(P, path, 15.0f, 0.3f,
				[&](const TrackSample& s, float side)
				{
					if (P.Zone(path, s, side) != ZoneKind::Park)
					{
						return;
					}

					for (const float far : { 7.0f, 19.0f, 33.0f, 48.0f })
					{
						const glm::vec3 p = P.Beside(s, side, far + P.R.Range(-3.0f, 3.0f));

						if (!P.Clear(p, 4.0f) || !P.Free(p, 3.0f))
						{
							continue;
						}

						if (P.R.Chance(0.6f))
						{
							RoundTree(P.S, p, P.R.Range(7.0f, 12.0f), P.R.Chance(0.2f) ? EnvBlossom : EnvLeaf, 1.0f);
						}
						else
						{
							Bush(P.S, p, P.R.Range(0.8f, 1.5f), P.R.Chance(0.5f) ? EnvBlossom : EnvLeaf);
						}
						++P.Counts.Props;
					}

					const glm::vec3 bench = P.Beside(s, side, 12.0f);

					if (P.Clear(bench, 2.0f))
					{
						Bench(P.S, bench, YawOf(glm::vec3(s.Right.x, 0, s.Right.z) * side));
					}
				});
		}

		void Grandstand(PropSink& s, const glm::vec3& p, float yaw, std::uint32_t pick)
		{
			if (Put(s, "Grandstand " + std::to_string(pick + 1), p, yaw))
			{
				return;
			}

			Rng rng(pick + 40u);
			const glm::vec3 up(0, 1, 0);
			const glm::mat3 r = RotY(yaw);
			FlatMesh& m = s.Flat(p);
			Footing(s, p, r, 16.0f, 6.0f, EnvConcrete);
			const auto local = [&](float x, float y, float z) { return p + r * glm::vec3(x, y, z); };
			constexpr int rows = 7;
			for (int row = 0; row < rows; ++row)
			{
				const float y = 1.0f + 0.75f * static_cast<float>(row);
				const float z = -4.6f + 1.35f * static_cast<float>(row);
				m.Box(local(0, y * 0.5f, z), { 15.6f, y * 0.5f, 0.68f }, r, row % 2 ? EnvConcrete : EnvContainer4);

				// The people: painted groups side by side, never the same two together.
				constexpr int groups = 7;
				const float width = 31.0f / static_cast<float>(groups);

				for (int k = 0; k < groups; ++k)
				{
					const SignRect cell = CrowdCell((row * 3 + k * 5 + rng.Int(0, 1) * 2) % CrowdStrips);
					const bool mirrored = rng.Chance(0.5f);
					const float u0 = mirrored ? cell.Max.x : cell.Min.x;
					const float u1 = mirrored ? cell.Min.x : cell.Max.x;
					const float x0 = -15.5f + width * static_cast<float>(k);
					const float zz = z - 0.1f;
					s.Crowd(p).Quad(local(x0, y, zz), local(x0 + width, y, zz), local(x0 + width, y + CrowdHeight, zz), local(x0, y + CrowdHeight, zz), { u0, cell.Max.y },
						{ u1, cell.Max.y }, { u1, cell.Min.y }, { u0, cell.Min.y }, glm::normalize(r * glm::vec3(0.0f, 0.55f, -1.0f)));
				}
			}

			// The roof on four masts, a band of light, and flags over it.
			m.Box(local(0, 9.4f, 0.4f), { 16.4f, 0.16f, 6.4f }, r, EnvWhitePaint);
			m.Box(local(0, 9.2f, -5.9f), { 16.4f, 0.4f, 0.12f }, r, EnvAccent);
			m.Box(local(0, 9.2f, -4.8f), { 15.0f, 0.05f, 0.2f }, r, EnvSignLight);

			for (const float x : { -15.5f, -5.2f, 5.2f, 15.5f })
			{
				m.Box(local(x, 5.0f, 5.4f), { 0.22f, 5.0f, 0.22f }, r, EnvMetalDark);
				m.Cylinder(local(x, 11.4f, 5.4f), up, 0.06f, 2.0f, 6, EnvMetal, EnvMetal);
				m.Box(local(x + 1.1f, 12.6f, 5.4f), { 1.05f, 0.65f, 0.03f }, r, x > 0.0f ? EnvAccent : EnvRedPaint);
			}
		}

		// Stands full of people along the start, with flags.
		void Grandstands(Placer& P)
		{
			const TrackPath& path = P.T.Main();
			const int n = static_cast<int>(path.Samples.size());

			for (const float side : { -1.0f, 1.0f })
			{
				for (const float at : { -62.0f, -24.0f, 16.0f, 54.0f })
				{
					const TrackSample& s = path.Samples[static_cast<std::size_t>(((static_cast<int>(at / path.Spacing)) % n + n) % n)];
					const glm::vec3 out = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side;
					const glm::vec3 along = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
					const float yaw = YawOf(-out);
					glm::vec3 p = P.Beside(s, side, 11.0f);

					if ((s.Flags & (TrackTunnel | TrackBridge | TrackNoWallLeft | TrackNoWallRight)) || !P.Site(p, yaw, 16.0f, 6.0f, 6.0f))
					{
						continue;
					}

					for (const float x : { -12.0f, 0.0f, 12.0f })
					{
						P.Take(p + along * x, 8.5f);
					}

					p.y = std::max(p.y, s.Position.y);
					Grandstand(P.S, p, yaw, static_cast<std::uint32_t>(at > 0.0f ? 1 : 0) + (side > 0.0f ? 2u : 0u));
					++P.Counts.Props;
				}
			}
		}

		// Logs stacked by the road, waiting for a truck.
		void LogPile(PropSink& s, const glm::vec3& p, float yaw)
		{
			if (Put(s, "Log Pile", p, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			const glm::mat3 r = RotY(yaw);
			for (int row = 0; row < 4; ++row)
			{
				for (int k = 0; k < 6 - row; ++k)
				{
					const glm::vec3 c = p + r * glm::vec3(0, 0.3f + 0.78f * static_cast<float>(row), -2.4f + 0.92f * (static_cast<float>(k) + 0.5f * static_cast<float>(row)));
					m.Cylinder(c, r * glm::vec3(1, 0, 0), 0.46f, 4.0f, 9, EnvTrunk, EnvWood);
				}
			}
		}

		// Yards: what the place makes, in stacks.
		void Yards(Placer& P, const TrackPath& path)
		{
			const Scenery kind = P.T.GetTheme().Kind;
			Along(P, path, 17.0f, 0.3f,
				[&](const TrackSample& s, float side)
				{
					if (P.Zone(path, s, side) != ZoneKind::Works || (s.Flags & (TrackTunnel | TrackBridge)))
					{
						return;
					}

					for (const float far : { 9.0f, 25.0f, 42.0f, 60.0f })
					{
						glm::vec3 p = P.Beside(s, side, far + P.R.Range(-1.0f, 2.0f));
						const float yaw = YawOf(s.Forward);

						if (!P.Free(p, 6.5f) || !P.Site(p, yaw, 4.5f, 6.5f, 2.5f))
						{
							continue;
						}

						P.Take(p, 6.5f);
						FlatMesh& m = P.S.Flat(p);

						if (kind == Scenery::Forest)
						{
							LogPile(P.S, p, yaw + glm::half_pi<float>());
						}
						else if (kind == Scenery::Harbor)
						{
							const int stack = P.R.Int(2, 5);

							for (int k = 0; k < stack; ++k)
							{
								for (const float x : { -1.35f, 1.35f })
								{
									Container(P.S, p + RotY(yaw) * glm::vec3(x, 2.6f * static_cast<float>(k), 0), yaw, EnvContainer0 + P.R.Int(0, 4));
								}
							}
						}
						else
						{
							switch (P.DistrictOf(path, s))
							{
							case District::Tanks:
								Tank(P.S, p, P.R.Range(3.8f, 5.6f), P.R.Range(8.0f, 15.0f), P.R.Chance(0.6f));
								break;
							case District::CoalYard:
								CoalHeap(P.S, p, yaw, static_cast<std::uint32_t>(P.R.Int(0, 999)));
								break;
							case District::OilField:
								Pumpjack(P.S, p, yaw + P.R.Range(-0.4f, 0.4f));
								break;
							default:
								for (const float x : { -2.6f, 0.0f, 2.6f })
								{
									ScrapStack(P.S, p + RotY(yaw) * glm::vec3(x, 0, 0), yaw, static_cast<std::uint32_t>(P.R.Int(0, 9999)));
								}

								break;
							}
						}

						++P.Counts.Props;
					}
				});
		}

		void Trees(Placer& P, const TrackPath& path, float spacing, float near, float far, const std::function<void(PropSink&, const glm::vec3&, float)>& tree,
			float minH, float maxH)
		{
			Along(P, path, spacing, 0.6f,
				[&](const TrackSample& s, float side)
				{
					const ZoneKind zone = P.Zone(path, s, side);

					if ((s.Flags & TrackTunnel) || zone == ZoneKind::Plaza || zone == ZoneKind::Works || ((zone == ZoneKind::Open || zone == ZoneKind::Village) && P.R.Chance(0.75f)))
					{
						return;
					}

					// Woods come in clumps; only a wood is thick everywhere.
					glm::vec3 p = P.Beside(s, side, P.R.Range(near, far));
					const bool country = P.T.GetTheme().Kind == Scenery::Forest || P.T.GetTheme().Kind == Scenery::Alpine;

					if (country && zone != ZoneKind::Woods && Bumps(glm::vec3(p.x, 0.0f, p.z) / 55.0f) < -0.1f)
					{
						return;
					}

					if (P.Clear(p, 3.0f) && P.Free(p, 2.0f))
					{
						tree(P.S, p, P.R.Range(minH, maxH));
						++P.Counts.Props;
					}
				});
		}

		// The street lamps of a region.
		struct LampLook
		{
			float Spacing = 0.0f; // 0: none.
			int Head = EnvLampHead;
			glm::vec3 Color{ 1.0f };
			bool Lit = false;
		};

		LampLook LampFor(const TrackTheme& theme)
		{
			switch (theme.Kind)
			{
			case Scenery::City:
				return { 32.0f, EnvLampHead, { 1.0f, 0.9f, 0.75f }, theme.Night };
			case Scenery::Harbor:
				return { 34.0f, EnvSodium, { 1.0f, 0.62f, 0.25f }, true };
			case Scenery::Eastern: // Two rows of sodium lamps: the orange pools a night road is driven by.
				return { 27.0f, EnvSodium, { 1.0f, 0.58f, 0.22f }, true };
			case Scenery::Refinery:
				return { 40.0f, EnvSodium, { 1.0f, 0.6f, 0.25f }, false };
			case Scenery::Freeway:
				return { 42.0f, EnvSodium, { 1.0f, 0.62f, 0.28f }, true };
			default:
				return {};
			}
		}

		void StreetLamp(PropSink& s, const glm::vec3& p, float yaw, const LampLook& look)
		{
			if (Put(s, "Street Lamp", p, yaw))
			{
				return;
			}

			PropLamp(s.Flat(p), p, yaw, 9.0f, look.Head);

			if (look.Lit)
			{
				s.Light(p + RotY(yaw) * glm::vec3(0.0f, 8.4f, -1.9f), look.Color, 2600.0f, 34.0f);
			}
		}

		void Lamps(Placer& P, const TrackPath& path)
		{
			const LampLook look = LampFor(P.T.GetTheme());
			int k = 0;

			for (float d = P.R.Range(0.0f, look.Spacing); d < path.Length; d += look.Spacing)
			{
				const int index = std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
				const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];
				float side = (k++ % 2) ? 1.0f : -1.0f;

				if ((s.Flags & TrackTunnel) || P.Flown(s))
				{
					continue;
				}

				// A little farther out where the same road, on another way round, is a little wider or
				// beside it, and else across the road.
				glm::vec3 p(0.0f);
				bool room = false;

				for (int half = 0; half < 2 && !room; ++half)
				{
					side = half == 0 ? side : -side;

					for (float off = 1.6f; off < 4.5f && !room && !(s.Flags & (side > 0.0f ? TrackNoWallRight : TrackNoWallLeft)); off += 0.7f)
					{
						p = P.Beside(s, side, off);
						room = P.Off(p, 1.0f);
					}
				}

				if (!room)
				{
					continue;
				}

				p.y = s.Position.y; // The light hangs over the road, whatever the ground does.
				const glm::vec3 inward = -glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side;
				StreetLamp(P.S, p, YawOf(inward), look);
				++P.Counts.Props;
			}
		}

		constexpr float OverpassRamp = 38.0f;

		// A road (or railway) bridge over the course: deck, girders, parapets, piers clear of the lanes.
		void Overpass(PropSink& s, const TrackSample& at, float skew, float reach, bool rail)
		{
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 across = glm::normalize(glm::vec3(at.Right.x, 0, at.Right.z));
			const glm::vec3 along = glm::normalize(glm::vec3(at.Forward.x, 0, at.Forward.z));
			const glm::vec3 run = glm::normalize(across + along * skew);
			const glm::mat3 r = Basis(run, up);
			const glm::vec3 deck = at.Position + up * 8.6f;
			const float half = rail ? 4.2f : 6.5f;
			UvMesh& u = s.Facade(at.Position);
			FlatMesh& m = s.Flat(at.Position);
			(void)u;
			m.Box(deck, { reach, 0.35f, half }, r, EnvConcrete);

			for (int k = -2; k <= 2; ++k)
			{
				// I-beams under the deck.
				const glm::vec3 g = deck + r * glm::vec3(0, -0.95f, static_cast<float>(k) * half * 0.42f);
				m.Box(g, { reach, 0.6f, 0.08f }, r, rail ? EnvRust : EnvConcreteDark);
				m.Box(g - up * 0.6f, { reach, 0.07f, 0.28f }, r, rail ? EnvRustDark : EnvConcreteDark);
			}

			for (const float z : { -1.0f, 1.0f })
			{
				m.Box(deck + r * glm::vec3(0, 0.75f, z * half), { reach, rail ? 0.25f : 0.5f, 0.16f }, r, rail ? EnvRust : EnvConcrete);

				for (float x = -reach; x <= reach; x += 3.0f)
				{
					m.Box(deck + r * glm::vec3(x, 1.55f, z * half), { 0.05f, 0.55f, 0.05f }, r, EnvMetalDark);
				}

				m.Cylinder(deck + r * glm::vec3(0, 2.1f, z * half), run, 0.06f, reach, 6, EnvMetal, EnvMetal);
			}

			// Solid ramps from the ends of the deck down to the ground, wherever that is.
			for (const float side : { -1.0f, 1.0f })
			{
				constexpr int Steps = 12;
				const glm::vec3 out = run * side;
				const glm::vec3 wide = r * glm::vec3(0, 0, half);
				const auto top = [&](int i)
				{
					const float t = static_cast<float>(i) / static_cast<float>(Steps);
					glm::vec3 q = deck + out * (reach + OverpassRamp * t);
					q.y = glm::mix(deck.y + 0.35f, std::min(s.Ground(q.x, q.z), deck.y) + 0.06f, t);
					return q;
				};

				for (int i = 0; i < Steps; ++i)
				{
					const glm::vec3 a = top(i);
					const glm::vec3 b = top(i + 1);
					m.Quad(a - wide, a + wide, b + wide, b - wide, EnvConcreteDark, &up);

					for (const float z : { -1.0f, 1.0f })
					{
						const glm::vec3 face = glm::normalize(wide) * z;
						const glm::vec3 a0 = a + wide * z;
						const glm::vec3 b0 = b + wide * z;
						const glm::vec3 a1(a0.x, std::min(s.Ground(a0.x, a0.z), a0.y) - 1.0f, a0.z);
						const glm::vec3 b1(b0.x, std::min(s.Ground(b0.x, b0.z), b0.y) - 1.0f, b0.z);
						m.Quad(a0, b0, b1, a1, EnvConcrete, &face);

						// The parapet follows the slope.
						const glm::vec3 lift = up * 0.9f;
						const glm::vec3 inner = face * -0.32f;
						const glm::vec3 inward = -face;
						m.Quad(a0, b0, b0 + lift, a0 + lift, EnvConcrete, &face);
						m.Quad(a0 + inner, b0 + inner, b0 + inner + lift, a0 + inner + lift, EnvConcrete, &inward);
						m.Quad(a0 + lift, b0 + lift, b0 + inner + lift, a0 + inner + lift, EnvConcrete, &up);

						if (i == Steps - 1)
						{
							m.Quad(b0, b0 + inner, b0 + inner + lift, b0 + lift, EnvConcrete, &out);
						}
					}
				}

				// The abutment's face under the deck.
				const glm::vec3 a = top(0);
				const glm::vec3 low(a.x, std::min(s.Ground(a.x, a.z), a.y) - 1.0f, a.z);
				const glm::vec3 back = -out;
				m.Quad(a - wide, a + wide, low + wide, low - wide, EnvConcrete, &back);
			}

			// Piers beyond the barriers, and more along the approaches.
			const float clear = (at.HalfWidth + 3.6f) / std::max(glm::dot(run, across), 0.4f);

			for (const float side : { -1.0f, 1.0f })
			{
				for (float x = clear; x < reach; x += 24.0f)
				{
					const glm::vec3 foot = at.Position + run * side * x;
					const float ground = s.Ground(foot.x, foot.z) - 1.0f;
					const float top = deck.y - 1.7f;

					if (x > clear && !s.Clear(foot, 1.5f))
					{
						continue;
					}

					for (const float z : { -0.55f, 0.55f })
					{
						m.Cylinder(glm::vec3(foot.x, (ground + top) * 0.5f, foot.z) + r * glm::vec3(0, 0, z * half), up, 0.7f, (top - ground) * 0.5f, 14, EnvConcrete, EnvConcrete);
					}

					m.Box(glm::vec3(foot.x, top + 0.35f, foot.z), { 0.9f, 0.45f, half }, r, EnvConcrete);
				}
			}
		}

		// Bridges over the course come first: the town and the woods are built around them.
		void Overpasses(Placer& P, const TrackPath& path, std::uint32_t seed)
		{
			Rng R(seed);
			const auto flat = [](const glm::vec3& v) { return glm::normalize(glm::vec3(v.x, 0.0f, v.z)); };

			// Bridges over the straights, away from the jumps, the start and the ends of a stretch.
			const bool whole = &path == &P.T.Main();
			const float from = path.Samples.front().Distance;
			const float lap = P.T.Main().Length;
			float next = whole ? 330.0f : 100.0f;
			const int samples = static_cast<int>(path.Samples.size());

			for (float d = whole ? 260.0f : 100.0f; d < path.Length - (whole ? 220.0f : 100.0f); d += 12.0f)
			{
				if (d < next)
				{
					continue;
				}

				const int index = static_cast<int>(d / path.Spacing);
				const TrackSample& s = path.Samples[static_cast<std::size_t>(std::min(index, samples - 1))];
				bool ok = std::abs(s.Curvature) < 0.006f && std::abs(s.Forward.y) < 0.06f;

				for (int k = -45; k <= 45 && ok; ++k)
				{
					const std::uint16_t flags = path.Samples[static_cast<std::size_t>(((index + k) % samples + samples) % samples)].Flags;
					ok = !(flags & (TrackJump | TrackTunnel | TrackBridge)) && (std::abs(k) > 14 || !(flags & (TrackNoWallLeft | TrackNoWallRight)));
				}

				// Nor over anybody's flight or landing.
				for (float back = -30.0f; back <= 30.0f && ok; back += 6.0f)
				{
					ok = P.T.FlightHeight(0, std::fmod(from + d + back + lap, lap)) <= 0.0f;
				}

				// Nothing of the course may run under the approaches.
				const float reach = s.HalfWidth + 10.0f;
				const float skew = R.Range(-0.3f, 0.3f);
				const glm::vec3 run = glm::normalize(flat(s.Right) + flat(s.Forward) * skew);

				for (const float side : { -1.0f, 1.0f })
				{
					for (float x = s.HalfWidth + 10.0f; x <= reach + OverpassRamp + 2.0f && ok; x += 6.0f)
					{
						const glm::vec3 q = s.Position + run * side * x;
						ok = P.Clear(q, 2.0f) && P.Free(q, 5.0f) && P.S.Ground(q.x, q.z) < s.Position.y + 6.0f && P.S.Ground(q.x, q.z) > s.Position.y - 5.0f;
					}

					// Nor a shortcut anywhere along it: they part from the road at a shallow angle.
					for (float x = 0.0f; x <= reach + OverpassRamp + 2.0f && ok; x += 3.0f)
					{
						ok = P.ClearOfShortcuts(s.Position + run * side * x, 6.0f);
					}
				}

				if (ok)
				{
					Overpass(P.S, s, skew, reach, R.Chance(0.45f));
					++P.Counts.Props;

					// Everything else keeps off it.
					for (float x = -reach - OverpassRamp; x <= reach + OverpassRamp; x += 5.0f)
					{
						P.Take(s.Position + run * x, 7.5f);
					}

					next = d + R.Range(420.0f, 640.0f);
				}
			}
		}

		void TrafficLight(PropSink& s, const glm::vec3& p, float yaw)
		{
			if (Put(s, "Traffic Light", p, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			const glm::vec3 inward = RotY(yaw) * glm::vec3(-1.0f, 0.0f, 0.0f);
			const glm::vec3 facing = RotY(yaw) * glm::vec3(0.0f, 0.0f, 1.0f);
			const glm::vec3 up(0, 1, 0);
			const glm::mat3 r = Basis(inward, up);
			m.Cylinder(p + up * 3.2f, up, 0.11f, 3.2f, 10, EnvMetalDark, EnvMetalDark);
			m.Cylinder(p + up * 6.3f + inward * 2.6f, inward, 0.07f, 2.6f, 8, EnvMetalDark, EnvMetalDark);

			for (const float x : { 0.0f, 3.2f, 5.0f })
			{
				const glm::vec3 c = p + up * (x == 0.0f ? 3.6f : 5.75f) + inward * x + facing * 0.2f;
				m.Box(c, { 0.2f, 0.52f, 0.14f }, r, EnvBlackPaint);

				for (int k = 0; k < 3; ++k)
				{
					m.Cylinder(c + up * (0.33f - 0.33f * static_cast<float>(k)) + facing * 0.15f, facing, 0.11f, 0.02f, 12, k == 0 ? EnvBeacon : (k == 1 ? EnvRust : EnvRoofGreen),
						k == 0 ? EnvBeacon : (k == 1 ? EnvRust : EnvRoofGreen));
				}
			}
		}

		void Shelter(PropSink& s, const glm::vec3& p, float yaw)
		{
			if (Put(s, "Bus Shelter", p, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			const glm::mat3 r = RotY(yaw);
			// Local -Z faces the road.
			m.Box(p + glm::vec3(0, 2.5f, 0), { 2.2f, 0.07f, 0.85f }, r, EnvMetalDark);

			for (const float x : { -2.05f, 2.05f })
			{
				for (const float z : { -0.7f, 0.7f })
				{
					m.Box(p + r * glm::vec3(x, 1.25f, z), { 0.05f, 1.25f, 0.05f }, r, EnvMetalDark);
				}
			}

			m.Box(p + r * glm::vec3(0, 1.35f, 0.72f), { 2.0f, 0.95f, 0.02f }, r, EnvGlassDark);
			m.Box(p + r * glm::vec3(0, 0.5f, 0.48f), { 1.5f, 0.05f, 0.23f }, r, EnvWood);

			for (const float x : { -1.2f, 1.2f })
			{
				m.Box(p + r * glm::vec3(x, 0.23f, 0.48f), { 0.05f, 0.23f, 0.18f }, r, EnvMetalDark);
			}
		}

		constexpr const char* StreetThings[] = { "Hydrant", "Bins", "News Boxes", "Street Sign", "Bollards" };

		void StreetThing(PropSink& s, const glm::vec3& p, float yaw, int which)
		{
			if (Put(s, StreetThings[which - 1], p, yaw))
			{
				return;
			}

			FlatMesh& m = s.Flat(p);
			const glm::vec3 up(0, 1, 0);
			const glm::mat3 r = RotY(yaw);

			switch (which)
			{
			case 1:
				// A hydrant.
				m.Cylinder(p + up * 0.35f, up, 0.13f, 0.35f, 10, EnvRedPaint, EnvRedPaint);
				m.Cylinder(p + up * 0.48f, r * glm::vec3(1, 0, 0), 0.07f, 0.22f, 8, EnvRedPaint, EnvMetal);
				m.Cone(p + up * 0.7f, up, 0.15f, 0.04f, 0.14f, 10, EnvRedPaint);
				break;
			case 2:
				// Bins, and what missed them.
				m.Cylinder(p + up * 0.5f, up, 0.32f, 0.5f, 12, EnvMetalDark, EnvBlackPaint);
				m.Box(p + r * glm::vec3(0.7f, 0.22f, 0.1f), { 0.3f, 0.22f, 0.25f }, RotY(1.1f), EnvBlackPaint);
				break;
			case 3:
				// A news box pair.
				m.Box(p + up * 0.62f, { 0.26f, 0.45f, 0.24f }, r, EnvContainer1);
				m.Box(p + r * glm::vec3(0.62f, 0.62f, 0), { 0.26f, 0.45f, 0.24f }, r, EnvRedPaint);

				for (const float x : { 0.0f, 0.62f })
				{
					m.Box(p + r * glm::vec3(x, 0.08f, 0), { 0.12f, 0.1f, 0.12f }, r, EnvMetalDark);
				}
				break;
			case 4:
				// A street sign.
				m.Cylinder(p + up * 1.4f, up, 0.04f, 1.4f, 6, EnvMetal, EnvMetal);
				m.Cylinder(p + up * 2.6f, r * glm::vec3(1, 0, 0), 0.36f, 0.02f, 16, EnvRedPaint, EnvRedPaint);
				m.Box(p + up * 2.6f, { 0.26f, 0.07f, 0.03f }, r, EnvWhitePaint);
				break;
			default:
				// A row of bollards.
				for (int k = -2; k <= 2; ++k)
				{
					m.Cylinder(p + r * glm::vec3(1, 0, 0) * static_cast<float>(k) * 1.3f + up * 0.45f, up, 0.09f, 0.45f, 8, EnvBlackPaint, EnvMetal);
				}
				break;
			}
		}

		// The clutter that makes a roadside: parked cars, signals, shelters, bins, wires, verges and
		// bridges, over every theme.
		void StreetLife(Placer& P, const TrackPath& path)
		{
			const Scenery kind = P.T.GetTheme().Kind;
			const bool town = kind == Scenery::City || kind == Scenery::Eastern;
			const bool green = kind == Scenery::Forest || kind == Scenery::Italian || kind == Scenery::Tropical || kind == Scenery::Alpine || kind == Scenery::Freeway;
			const bool dry = kind == Scenery::Canyon || kind == Scenery::Refinery || kind == Scenery::Harbor;
			const glm::vec3 up(0, 1, 0);

			const auto flat = [](const glm::vec3& v) { return glm::normalize(glm::vec3(v.x, 0.0f, v.z)); };

			if (P.S.Parked)
			{
				const float spacing = town ? 13.0f : (kind == Scenery::Harbor || kind == Scenery::Italian || kind == Scenery::Tropical ? 48.0f : 150.0f);
				Along(P, path, spacing, 0.45f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, 5.4f);

						if (!(s.Flags & (TrackTunnel | TrackBridge)) && std::abs(s.Curvature) < 0.012f && P.Clear(p, 1.6f) && P.Free(p, 1.0f))
						{
							P.S.Parked(p, YawOf(flat(s.Forward) * side) + P.R.Range(-0.04f, 0.04f));
							++P.Counts.Props;
						}
					});
			}

			if (town || kind == Scenery::Italian)
			{
				Along(P, path, 21.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(3.1f, 3.7f));

						if ((s.Flags & TrackTunnel) || !P.Off(p, 3.0f))
						{
							return;
						}

						const glm::vec3 out = flat(s.Right) * side;
						const float yaw = YawOf(-out);

						if (const int which = P.R.Int(0, 5); which > 0)
						{
							StreetThing(P.S, p, yaw, which);
						}
						else if (P.Off(p + out * 1.8f, 4.0f))
						{
							// Longer and deeper than the rest: not in the wedge where two roads part.
							Shelter(P.S, p + out * 1.8f, yaw);
						}

						++P.Counts.Props;
					});
			}

			if (town)
			{
				Along(P, path, 170.0f, 0.3f,
					[&](const TrackSample& s, float side)
					{
						glm::vec3 p = P.Beside(s, side, 1.9f);
						p.y = s.Position.y;

						// The arm reaches 5 m in: clear of flying cars and of a shortcut beside the road.
						if (!(s.Flags & (TrackTunnel | TrackNoWallLeft | TrackNoWallRight)) && !P.Flown(s) && P.Off(p, 1.5f) && P.ClearOfShortcuts(p - flat(s.Right) * side * 5.0f, 1.5f))
						{
							TrafficLight(P.S, p, YawOf(flat(s.Forward) * side));
							++P.Counts.Props;
						}
					});
			}

			// Long grass and weeds along the foot of the barrier.
			if (green || dry)
			{
				Along(P, path, green ? 2.6f : 5.5f, 0.6f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(2.4f, green ? 9.0f : 14.0f));

						if (!(s.Flags & TrackTunnel) && P.Clear(p, -0.9f))
						{
							Tuft(P.S, p, P.R.Range(0.5f, 1.15f), dry || P.R.Chance(kind == Scenery::Italian ? 0.5f : 0.2f));
						}
					});
				Along(P, path, green ? 15.0f : 40.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(3.5f, 18.0f));

						if (!(s.Flags & TrackTunnel) && P.Clear(p, 0.6f))
						{
							Bush(P.S, p, P.R.Range(0.7f, 1.6f), EnvLeaf);
							++P.Counts.Props;
						}
					});
			}

			if (!path.Closed)
			{
				return;
			}

			// Poles and wires down one side.
			if (!town && kind != Scenery::Tropical)
			{
				const float offsets[] = { -1.05f, -0.55f, 0.55f, 1.05f };
				glm::vec3 lastTop(0.0f);
				bool strung = false;

				for (float d = 10.0f; d < path.Length - 10.0f; d += 38.0f)
				{
					const TrackSample& s = path.Samples[static_cast<std::size_t>(std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1))];
					const glm::vec3 p = P.Beside(s, 1.0f, 6.2f);

					if ((s.Flags & (TrackTunnel | TrackNoWallRight)) || !P.Clear(p, 0.6f))
					{
						strung = false;
						continue;
					}

					const glm::vec3 across = flat(s.Right);
					TelephonePole(P.S.Flat(p), p, YawOf(flat(s.Forward)));
					const glm::vec3 top = p + up * 8.65f;

					if (strung)
					{
						Wires(P.S.Flat(p), lastTop, top, across, offsets, 4, 0.7f);
					}

					lastTop = top;
					strung = true;
					++P.Counts.Props;
				}
			}
		}

	} // namespace

	namespace
	{

		// The bumper between two roads that part: a striped nose with the walls running off behind it,
		// a board with an arrow each way over it, and lamps.
		void Splitter(PropSink& s, const TrackSplit& split, bool night)
		{
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 f = split.Forward;
			const glm::vec3 r = glm::normalize(glm::cross(f, up));
			const glm::mat3 basis(r, up, -f);
			const float hw = std::clamp(split.HalfGap - 0.1f, 0.9f, 1.5f);
			const float foot = split.Position.y - 0.35f;
			const float top = split.Position.y + 1.25f;
			FlatMesh& m = s.Flat(split.Position);
			UvMesh& u = s.Sign(split.Position);
			const SignRect rect = SignCell(SignStripes);
			const auto rib = [&](const glm::vec3& a, const glm::vec3& b, float ua, float ub)
			{
				u.Quad(glm::vec3(a.x, foot, a.z), glm::vec3(b.x, foot, b.z), glm::vec3(b.x, top, b.z), glm::vec3(a.x, top, a.z), { glm::mix(rect.Min.x, rect.Max.x, ua), rect.Max.y },
					{ glm::mix(rect.Min.x, rect.Max.x, ub), rect.Max.y }, { glm::mix(rect.Min.x, rect.Max.x, ub), rect.Min.y }, { glm::mix(rect.Min.x, rect.Max.x, ua), rect.Min.y });
			};
			// Round the nose from the left flank to the right one (as a driver meets it), the stripes
			// falling away to both sides from the middle.
			constexpr int Ribs = 12;
			const auto around = [&](int k)
			{
				const float a = glm::pi<float>() * static_cast<float>(k) / Ribs;
				return split.Position + r * (-std::cos(a) * hw) - f * (std::sin(a) * hw * 1.1f);
			};

			for (int k = 0; k < Ribs; ++k)
			{
				const auto tint = [](int i) { return std::abs(static_cast<float>(i) / Ribs - 0.5f) * 1.0f + 0.02f; };
				rib(around(k), around(k + 1), tint(k), tint(k + 1));
			}

			const glm::vec3 back = f * 5.0f;
			rib(split.Position - r * hw + back * 1.0f, split.Position - r * hw, 0.98f, 0.52f);
			rib(split.Position + r * hw, split.Position + r * hw + back * 1.0f, 0.52f, 0.98f);
			m.Box(split.Position + f * 2.5f + up * 1.27f, { hw + 0.04f, 0.05f, 2.5f }, basis, EnvBlackPaint);
			m.Cylinder(split.Position + up * 1.27f, up, hw + 0.04f, 0.05f, 24, EnvBlackPaint, EnvBlackPaint);
			// The board.
			const glm::vec3 board = split.Position + f * 1.2f + up * 3.1f;

			for (const float side : { -1.0f, 1.0f })
			{
				m.Cylinder(split.Position + f * 1.35f + r * side * 0.9f + up * 2.2f, up, 0.07f, 1.1f, 8, EnvMetalDark, EnvMetalDark);
				m.Box(board + r * side * 1.75f + up * 1.15f, { 0.2f, 0.2f, 0.12f }, basis, EnvNeonYellow);
			}

			m.Box(board + f * 0.09f, { 1.9f, 0.95f, 0.06f }, basis, EnvBlackPaint);
			Printed(u, SignFork, board, -f, 1.84f, 0.92f);
			if (night)
			{
				s.Light(split.Position - f * 3.0f + up * 3.5f, { 1.0f, 0.72f, 0.2f }, 260.0f, 14.0f);
			}
		}

		// What a race passes through or over stays free of the place's props.
		void KeepClear(Placer& P, const Track& track)
		{
			for (const TrackSplit& split : track.GetSplits())
			{
				P.Take(split.Position, 5.0f);
			}

			for (const TargetSpot& spot : PlaceExtras(track).Targets)
			{
				P.Take(spot.At - spot.In * 2.5f, 4.5f);
			}

			for (const TrackStunt& stunt : track.GetStunts())
			{
				P.Take(stunt.Centre, stunt.HalfWidth + 26.0f);
				P.Take(track.Sample(0, stunt.Lip - 62.0f).Position, stunt.HalfWidth + 7.0f);
			}
		}

		// What needs room of its own beside a road.
		void LayOutRoad(Placer& P, const TrackPath& path)
		{
			const Scenery kind = P.T.GetTheme().Kind;

			if (HasStreets(kind) && kind != Scenery::Italian && kind != Scenery::Tropical)
			{
				SideStreets(P, path);
			}

			LocalPlaces(P, path);
			Parks(P, path);
			Yards(P, path);
		}

		// The houses, trees and works along a road.
		void DressRoad(Placer& P, const TrackPath& path)
		{
			const TrackTheme& theme = P.T.GetTheme();
			const bool branch = !path.Closed;

			switch (theme.Kind)
			{
			case Scenery::City:
			{
				for (const float side : { -1.0f, 1.0f })
				{
					for (const BuildingRow& row : RowsFor(theme.Kind))
					{
						Buildings(P, path, side, row);
					}
				}
				Lamps(P, path);
				Trees(P, path, 30.0f, 3.5f, 5.0f, [&](PropSink& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvLeaf, 0.8f); }, 5.0f, 7.0f);
				break;
			}
			case Scenery::Harbor:
			{
				for (const float side : { -1.0f, 1.0f })
				{
					for (const BuildingRow& row : RowsFor(theme.Kind))
					{
						Buildings(P, path, side, row);
					}
				}
				Along(P, path, 15.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(6.0f, 30.0f));

						if (!P.Clear(p, 8.0f) || !P.Free(p, 6.5f))
						{
							return;
						}

						P.Take(p, 6.5f);
						FlatMesh& m = P.S.Flat(p);
						const float yaw = YawOf(s.Forward) + (P.R.Chance(0.3f) ? glm::half_pi<float>() : 0.0f);
						const int stack = P.R.Int(1, 4);

						for (int k = 0; k < stack; ++k)
						{
							Container(P.S, p + glm::vec3(0, 2.6f * static_cast<float>(k), 0), yaw + P.R.Range(-0.05f, 0.05f), EnvContainer0 + P.R.Int(0, 4));
						}

						++P.Counts.Props;
					});
				if (!branch)
				{
					Along(P, path, 260.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 40.0f);

							if (P.Clear(p, 16.0f) && P.Free(p, 12.0f))
							{
								P.Take(p, 12.0f);
								Crane(P.S, p, YawOf(glm::vec3(s.Right.x, 0, s.Right.z) * side), 28.0f);
								++P.Counts.Props;
							}
						});
				}
				Lamps(P, path);
				break;
			}
			case Scenery::Canyon:
			{
				// Spires left standing where the walls wore away; the tables are the land itself.
				Along(P, path, 120.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const float radius = P.R.Range(3.5f, 8.0f);
						glm::vec3 p = P.Beside(s, side, P.R.Range(26.0f, 130.0f));

						if (!P.Site(p, 0.0f, radius * 1.7f, radius * 1.7f, 7.0f))
						{
							return;
						}

						for (int k = 0; k < 8; ++k)
						{
							const float a = static_cast<float>(k) * 0.785f;
							p.y = std::min(p.y, P.S.Ground(p.x + std::cos(a) * radius * 1.7f, p.z + std::sin(a) * radius * 1.7f));
						}

						P.Take(p, radius * 1.6f);
						Mesa(P.S, p - glm::vec3(0, 1.0f, 0), radius, P.R.Range(12.0f, 30.0f), P.R);
						++P.Counts.Props;
					});
				Trees(P, path, 12.0f, 4.0f, 45.0f, [&](PropSink& m, const glm::vec3& p, float h) { Cactus(m, p, h, P.R.Range(0.0f, 6.0f)); }, 3.0f, 6.0f);
				Along(P, path, 16.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(4.0f, 25.0f));

						if (P.Clear(p, 3.0f))
						{
							const float size = P.R.Range(1.0f, 3.5f);
							Rock(P.S, p, size, P.R, EnvRock);
							P.Take(p, size); // No board goes up through it.
							++P.Counts.Props;
						}
					});
				if (!branch)
				{
					Along(P, path, 280.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 10.0f);

							const float yaw = YawOf(-glm::vec3(s.Right.x, 0, s.Right.z) * side) + glm::half_pi<float>() * 0.5f * side;

							if (P.Clear(p, 6.0f) && BoardFits(P, p, yaw, 6.5f, 5.0f))
							{
								P.Take(p, 6.5f);
								Billboard(P.S, p, yaw,
									P.R.Int(0, SignAdCount - 1), 5.0f, false);
							}
						});
				}
				break;
			}
			case Scenery::Alpine:
			{
				Trees(P, path, 6.0f, 4.0f, 70.0f, [&](PropSink& m, const glm::vec3& p, float h) { Pine(m, p, h, P.R.Chance(0.7f), EnvLeafDark); }, 8.0f, 18.0f);
				Trees(P, path, 9.0f, 70.0f, 160.0f, [&](PropSink& m, const glm::vec3& p, float h) { Pine(m, p, h, P.R.Chance(0.8f), EnvLeafDark); }, 10.0f, 22.0f);
				Along(P, path, 20.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(4.0f, 40.0f));

						if (P.Clear(p, 4.0f))
						{
							Rock(P.S, p, P.R.Range(1.5f, 5.0f), P.R, EnvRock);
							++P.Counts.Props;
						}
					});
				Along(P, path, 60.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						glm::vec3 p = P.Beside(s, side, P.R.Range(16.0f, 60.0f));

						const ZoneKind zone = P.Zone(path, s, side);
						const bool here = zone == ZoneKind::Village || (zone == ZoneKind::None && P.R.Chance(0.25f));

						if (here && P.Free(p, 8.0f) && P.Site(p, YawOf(s.Forward), 7.0f, 6.0f, 4.5f))
						{
							P.Take(p, 8.0f);
							Chalet(P.S, p, YawOf(s.Forward), true);
							++P.Counts.Props;
						}
					});
				break;
			}
			case Scenery::Eastern:
			{
				Lamps(P, path);
				for (const float side : { -1.0f, 1.0f })
				{
					for (const BuildingRow& row : RowsFor(theme.Kind))
					{
						Buildings(P, path, side, row);
					}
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

					if (!P.Spans(s, span + 1.0f))
					{
						continue;
					}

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
				Trees(P, path, 55.0f, 4.0f, 7.0f, [&](PropSink& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvBlossom, 1.1f); }, 5.0f, 7.0f);
				if (!branch)
				{
					Along(P, path, 420.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 40.0f);

							if (P.Clear(p, 14.0f) && P.Free(p, 9.0f))
							{
								P.Take(p, 9.0f);
								Pagoda(P.S, p, YawOf(s.Forward), 7.0f, 5);
								++P.Counts.Props;
							}
						});
				}
				break;
			}
			case Scenery::Tropical:
			{
				Trees(P, path, 8.0f, 3.5f, 40.0f, [&](PropSink& m, const glm::vec3& p, float h) { Palm(m, p, h, P.R.Range(0.05f, 0.3f), P.R.Range(0.0f, 6.28f)); }, 8.0f, 14.0f);
				Along(P, path, 38.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(10.0f, 30.0f));

						if (P.Clear(p, 4.0f) && P.Free(p, 3.0f))
						{
							P.Take(p, 3.0f);
							Hut(P.S, p, P.R.Range(0.0f, 6.0f));
							++P.Counts.Props;
						}
					});
				for (const float side : { -1.0f, 1.0f })
				{
					for (const BuildingRow& row : RowsFor(theme.Kind))
					{
						Buildings(P, path, side, row);
					}
				}
				Trees(P, path, 18.0f, 3.0f, 12.0f, [&](PropSink& m, const glm::vec3& p, float h) { Bush(m, p, h, P.R.Chance(0.3f) ? EnvBlossom : EnvLeaf); }, 1.0f, 1.8f);
				break;
			}
			case Scenery::Refinery:
			{
				// Every stretch of the road is another trade. The big pieces first.
				const auto fits = [&](const glm::vec3& p, float radius) { return P.Clear(p, radius + 2.0f) && P.Free(p, radius); };
				Along(P, path, 74.0f, 0.2f,
					[&](const TrackSample& s, float side)
					{
						const float yaw = YawOf(glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * -side); // Facing the road.
						const auto pick = static_cast<std::uint32_t>(P.R.Int(0, 9999));

						if (s.Flags & (TrackTunnel | TrackBridge))
						{
							return;
						}

						switch (P.DistrictOf(path, s))
						{
						case District::Foundry:
						{
							glm::vec3 p = P.Beside(s, side, 13.5f);

							if (P.Free(p, 14.0f) && P.Site(p, yaw, 13.5f, 8.5f, 3.5f))
							{
								P.Take(p, 14.0f);
								Foundry(P.S, p, yaw);
								++P.Counts.Props;
							}

							break;
						}
						case District::Cooling:
						{
							const glm::vec3 p = P.Beside(s, side, P.R.Range(42.0f, 58.0f));

							if (fits(p, 17.0f))
							{
								P.Take(p, 17.0f);
								CoolingTower(P.S, p, 15.0f, P.R.Range(38.0f, 48.0f));
								++P.Counts.Props;
							}

							break;
						}
						case District::Scrapyard:
						{
							const glm::vec3 p = P.Beside(s, side, 21.0f);

							if (fits(p, 11.0f))
							{
								P.Take(p, 11.0f);
								ScrapCrane(P.S, p, yaw + P.R.Range(-1.0f, 1.0f));
								++P.Counts.Props;
							}

							break;
						}
						case District::CoalYard:
						{
							const glm::vec3 p = P.Beside(s, side, P.R.Range(20.0f, 26.0f));

							if (fits(p, 10.0f))
							{
								P.Take(p, 10.0f);
								CoalHeap(P.S, p, yaw + glm::pi<float>(), pick);
								++P.Counts.Props;
							}

							break;
						}
						default:
							break;
						}
					});
				Along(P, path, 21.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						const float yaw = YawOf(s.Forward);
						const auto pick = static_cast<std::uint32_t>(P.R.Int(0, 9999));

						switch (P.DistrictOf(path, s))
						{
						case District::Tanks:
						{
							const float radius = P.R.Range(6.0f, 13.0f);
							const glm::vec3 p = P.Beside(s, side, P.R.Range(9.0f, 60.0f) + radius);

							if (fits(p, radius))
							{
								P.Take(p, radius);
								Tank(P.S, p, radius, P.R.Range(8.0f, 17.0f), P.R.Chance(0.4f));
								++P.Counts.Props;
							}

							break;
						}
						case District::OilField:
						{
							const glm::vec3 p = P.Beside(s, side, P.R.Range(7.0f, 60.0f));

							if (fits(p, 4.0f))
							{
								P.Take(p, 4.0f);
								Pumpjack(P.S, p, yaw + P.R.Range(-0.5f, 0.5f));
								++P.Counts.Props;
							}

							break;
						}
						case District::Scrapyard:
						{
							for (const float far : { 6.5f, 10.0f, 16.0f, 28.0f, 34.0f })
							{
								const glm::vec3 p = P.Beside(s, side, far);

								if (P.R.Chance(0.8f) && fits(p, 2.4f))
								{
									P.Take(p, 2.4f);
									ScrapStack(P.S, p, yaw + P.R.Range(-0.2f, 0.2f), pick + static_cast<std::uint32_t>(far));
									++P.Counts.Props;
								}
							}

							break;
						}
						case District::Foundry:
						case District::CoalYard:
						{
							const glm::vec3 p = P.Beside(s, side, P.R.Range(8.0f, 34.0f));

							if (fits(p, 6.5f))
							{
								P.Take(p, 6.5f);
								Container(P.S, p, yaw + (P.R.Chance(0.3f) ? 1.4f : 0.0f), EnvContainer0 + P.R.Int(0, 4));
								++P.Counts.Props;
							}

							break;
						}
						default:
							break;
						}
					});
				// A power line marches across the flats.
				Along(P, path, 190.0f, 0.15f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(34.0f, 48.0f));

						if (side > 0.0f && fits(p, 4.5f))
						{
							P.Take(p, 4.5f);
							Pylon(P.S, p, YawOf(s.Forward), 34.0f);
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
								FlareStack(P.S, p, P.R.Range(30.0f, 45.0f));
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
					// Works in three rows, sheet and rust; a few old brick houses are left behind them.
					for (const float back : { 15.0f, 46.0f, 84.0f })
					{
						Along(P, path, back < 20.0f ? 44.0f : 36.0f, 0.3f,
							[&](const TrackSample& s, float side)
							{
								const ZoneKind zone = P.Zone(path, s, side);

								if (zone == ZoneKind::Open || (s.Flags & (TrackTunnel | TrackBridge)))
								{
									return;
								}

								const auto size = static_cast<std::size_t>(P.R.Int(0, static_cast<int>(std::size(FactorySizes)) - 1));
								const float hw = FactorySizes[size].x;
								const float hd = FactorySizes[size].y;
								glm::vec3 p = P.Beside(s, side, back + hd);
								const float yaw = YawOf(glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * -side);
								const float radius = std::sqrt(hw * hw + hd * hd) * 0.85f;

								if (P.Free(p, radius) && P.Site(p, yaw, hw + 1.0f, hd + 1.5f, 3.5f))
								{
									P.Take(p, radius);
									Factory(P.S, p, yaw, size);
									++P.Counts.Props;
								}
							});
					}


					for (const float side : { -1.0f, 1.0f })
					{
						for (const BuildingRow& row : RowsFor(theme.Kind))
						{
							Buildings(P, path, side, row);
						}
					}
				}
				Lamps(P, path);
				break;
			}
			case Scenery::Forest:
			{
				Trees(P, path, 5.0f, 4.0f, 60.0f, [&](PropSink& m, const glm::vec3& p, float h) { Pine(m, p, h, false, P.R.Chance(0.5f) ? EnvLeafDark : EnvLeaf); }, 9.0f, 20.0f);
				Trees(P, path, 8.0f, 60.0f, 150.0f, [&](PropSink& m, const glm::vec3& p, float h) { Pine(m, p, h, false, P.R.Chance(0.6f) ? EnvLeafDark : EnvLeaf); }, 12.0f, 24.0f);
				Trees(P, path, 11.0f, 4.0f, 40.0f, [&](PropSink& m, const glm::vec3& p, float h) { RoundTree(m, p, h, P.R.Chance(0.3f) ? EnvLeafLight : EnvLeaf); }, 7.0f, 12.0f);
				Along(P, path, 40.0f, 0.5f,
					[&](const TrackSample& s, float side)
					{
						const glm::vec3 p = P.Beside(s, side, P.R.Range(4.0f, 25.0f));

						if (P.Clear(p, 4.0f))
						{
							Rock(P.S, p, P.R.Range(1.0f, 3.0f), P.R, EnvRock);
							++P.Counts.Props;
						}
					});
				Along(P, path, 60.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						glm::vec3 p = P.Beside(s, side, P.R.Range(14.0f, 45.0f));

						const ZoneKind zone = P.Zone(path, s, side);
						const bool here = zone == ZoneKind::Village || (zone == ZoneKind::None && P.R.Chance(0.25f));

						if (here && P.Free(p, 8.0f) && P.Site(p, YawOf(s.Forward), 7.0f, 6.0f, 4.5f))
						{
							P.Take(p, 8.0f);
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
							Cypress(P.S, p, P.R.Range(10.0f, 14.0f));
							++P.Counts.Props;
						}
					});
				for (const float side : { -1.0f, 1.0f })
				{
					for (const BuildingRow& row : RowsFor(theme.Kind))
					{
						Buildings(P, path, side, row);
					}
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

							if (P.Free(p, radius * 0.8f) && P.Site(p, yaw, w * 0.5f + 1.5f, d * 0.5f + 1.5f, 5.0f))
							{
								P.Take(p, radius * 0.8f);
								const bool tower = k == 0 && P.R.Chance(0.4f);
								const float turned = yaw + P.R.Range(-0.3f, 0.3f);
								const float tall = P.R.Range(6.0f, 13.0f);
								Building(P.S, p, turned, tower ? 6.0f : w < 11.0f ? 9.0f : 13.0f, tower ? 6.0f : 10.0f, tower ? 26.0f : tall < 9.5f ? 8.0f : 12.0f, 2, Roof::Hip, EnvRoofTerracotta);
								++P.Counts.Props;
							}
						}

						for (int k = 0; k < 6; ++k)
						{
							glm::vec3 p = centre + glm::vec3(P.R.Range(-40.0f, 40.0f), 0.0f, P.R.Range(-40.0f, 40.0f));
							p.y = P.S.Ground(p.x, p.z);

							if (P.Clear(p, 2.0f))
							{
								Cypress(P.S, p, P.R.Range(9.0f, 14.0f));
							}
						}
					});
				Along(P, path, 70.0f, 0.4f,
					[&](const TrackSample& s, float side)
					{
						// A vineyard: parallel rows running away from the road.
						const glm::vec3 p = P.Beside(s, side, P.R.Range(20.0f, 40.0f));

						const ZoneKind zone = P.Zone(path, s, side);

						if (!P.Clear(p, 22.0f) || !P.Free(p, 17.0f) || (zone != ZoneKind::Open && zone != ZoneKind::None))
						{
							return;
						}

						FlatMesh& m = P.S.Flat(p);
						const glm::vec3 out = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side;
						const glm::vec3 along = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));

						for (int row = -6; row <= 6; ++row)
						{
							const glm::vec3 c = p + along * (static_cast<float>(row) * 2.6f);

							for (int k = -4; k < 4; ++k)
							{
								const auto at = [&](int i)
								{
									const glm::vec3 q = c + out * (4.0f * static_cast<float>(i));
									return glm::vec3(q.x, P.S.Ground(q.x, q.z), q.z);
								};
								const glm::vec3 a = at(k);
								const glm::vec3 b = at(k + 1);
								const glm::vec3 way = b - a;
								m.Box((a + b) * 0.5f + glm::vec3(0, 0.75f, 0), { 0.32f, 0.6f, glm::length(way) * 0.42f }, Basis(along, glm::cross(way, along).y > 0.0f ? glm::cross(way, along) : glm::cross(along, way)), EnvVine);
								m.Box(a + glm::vec3(0, 0.7f, 0), { 0.05f, 0.9f, 0.05f }, glm::mat3(1.0f), EnvWoodDark);
							}
						}

						P.Take(p, 17.0f);
						++P.Counts.Props;
					});
				Trees(P, path, 15.0f, 8.0f, 90.0f, [&](PropSink& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvLeaf, 1.3f); }, 4.0f, 6.0f);
				Trees(P, path, 24.0f, 30.0f, 140.0f, [&](PropSink& m, const glm::vec3& p, float h) { Cypress(m, p, h); }, 8.0f, 13.0f);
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
							glm::vec3 p = P.Beside(s, side, 30.0f);

							if (P.Free(p, 5.0f) && P.Site(p, YawOf(s.Forward), 4.0f, 4.0f, 4.0f))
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
				Lamps(P, path);
				if (!branch)
				{
					int k = 0;
					for (float d = 300.0f; d < path.Length - 50.0f; d += 520.0f, ++k)
					{
						const int index = std::clamp(static_cast<int>(d / path.Spacing), 0, static_cast<int>(path.Samples.size()) - 1);
						const TrackSample& s = path.Samples[static_cast<std::size_t>(index)];

						if (P.Spans(s, s.HalfWidth + 2.5f))
						{
							Gantry(P.S, s.Position, glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)), s.HalfWidth + 2.5f, 7.5f,
								k % 2 ? EnvSignBlue : EnvSignGreen, false);
							++P.Counts.Props;
						}
					}
					Along(P, path, 110.0f, 0.3f,
						[&](const TrackSample& s, float side)
						{
							const glm::vec3 p = P.Beside(s, side, 14.0f);

							if (P.Clear(p, 9.0f) && P.Free(p, 5.0f) && BoardFits(P, p, YawOf(-glm::vec3(s.Forward.x, 0, s.Forward.z)) + 0.3f * side, 7.5f, 7.0f))
							{
								P.Take(p, 5.0f);

								if (P.R.Chance(P.Zone(path, s, side) == ZoneKind::Plaza ? 0.9f : 0.5f))
								{
									ScreenMast(P.S, p, YawOf(-glm::vec3(s.Forward.x, 0, s.Forward.z)) + 0.3f * side, P.R.Int(0, ScreenCount - 1), 8.0f, 7.0f);
								}
								else
								{
									Billboard(P.S, p, YawOf(-glm::vec3(s.Right.x, 0, s.Right.z) * side) + 0.4f * side, P.R.Int(0, SignAdCount - 1), 7.0f, true);
								}
							}
						});
				}
				{
					for (const float side : { -1.0f, 1.0f })
					{
						for (const BuildingRow& row : RowsFor(theme.Kind))
						{
							Buildings(P, path, side, row);
						}
					}
				}
				Trees(P, path, 14.0f, 8.0f, 40.0f, [&](PropSink& m, const glm::vec3& p, float h) { RoundTree(m, p, h, EnvLeafDark); }, 6.0f, 10.0f);
				break;
			}
			}
		}

		// Hoardings and screens the drivers see coming, on every course.
		void Hoardings(Placer& P, const TrackPath& path)
		{
			const TrackTheme& theme = P.T.GetTheme();
			const bool modern = theme.Kind == Scenery::City || theme.Kind == Scenery::Eastern || theme.Kind == Scenery::Freeway || theme.Kind == Scenery::Harbor || theme.Kind == Scenery::Refinery;
			int k = 0;
			Along(P, path, modern ? 210.0f : 330.0f, 0.25f,
				[&](const TrackSample& s, float side)
				{
					const glm::vec3 p = P.Beside(s, side, P.R.Range(11.5f, 14.0f));

					if ((s.Flags & (TrackTunnel | TrackBridge)) || !P.Clear(p, 8.0f) || !P.Free(p, 4.0f))
					{
						return;
					}

					const float yaw = YawOf(-glm::vec3(s.Forward.x, 0, s.Forward.z)) + 0.25f * side;

					if (!BoardFits(P, p, yaw, 6.5f, 6.0f))
					{
						return;
					}

					P.Take(p, 6.5f);

					if (modern && ++k % 2 == 0)
					{
						ScreenMast(P.S, p, yaw, P.R.Int(0, ScreenCount - 1), 7.0f, 6.0f);
					}
					else
					{
						Billboard(P.S, p, yaw, P.R.Int(0, SignAdCount - 1), 6.0f, theme.Night);
					}

					++P.Counts.Props;
				});
		}

		// A road of the place, or a stretch of one: each once, whoever races on it.
		struct Way
		{
			Placer& P; // Of the way round it belongs to.
			std::shared_ptr<const TrackPath> Path; // Closed: of a lap, not of a shortcut or a shut road.
			bool Shut = false;
		};

		// The parts of a road that run along none of these.
		std::vector<TrackPath> PartsAwayFrom(const std::vector<Way>& ways, const TrackPath& path)
		{
			constexpr float Same = 12.0f; // The same road is a little different on another way round.
			constexpr float Shortest = 40.0f;
			std::vector<TrackPath> parts;
			bool going = false;

			for (const TrackSample& s : path.Samples)
			{
				const bool there = std::any_of(ways.begin(), ways.end(),
					[&](const Way& way)
					{
						return std::any_of(way.Path->Samples.begin(), way.Path->Samples.end(),
							[&](const TrackSample& other)
							{
								const glm::vec3 to = other.Position - s.Position;
								return to.x * to.x + to.z * to.z < Same * Same && std::abs(to.y) < 5.0f && std::abs(glm::dot(other.Forward, s.Forward)) > 0.8f;
							});
					});

				if (!there && !going)
				{
					parts.push_back(path);
					parts.back().Samples.clear();
				}

				if (!there)
				{
					parts.back().Samples.push_back(s);
				}

				going = !there;
			}

			for (TrackPath& part : parts)
			{
				part.Length = static_cast<float>(part.Samples.size()) * part.Spacing;
			}

			std::erase_if(parts, [](const TrackPath& part) { return part.Length < Shortest; });
			return parts;
		}

		void ScatterPlace(Placer& P, std::uint32_t seed)
		{
			const Track& track = P.T;
			PropSink& sink = P.S;

			// The rest keeps off what the course file placed.
			for (const CourseLandmark& mark : track.GetDesign().Landmarks)
			{
				const bool still = mark.Path.empty();
				const float room = mark.Kind == "refinery" || mark.Kind == "stadium" ? 48.0f : mark.Kind == "castle" ? 34.0f : mark.Kind == "sawmill" || mark.Kind == "gasstation" ? 22.0f : 16.0f;

				if (still)
				{
					P.Take({ mark.At.x, 0.0f, mark.At.y }, room * mark.Size);
				}
				else if (mark.Kind == "train")
				{
					for (const glm::vec3& p : SmoothPath(mark.Path, false, 6.0f))
					{
						P.Take(p, 4.0f);
					}
				}
				else if (mark.Kind == "cablecar")
				{
					for (const glm::vec3& p : mark.Path)
					{
						P.Take(p, 5.0f);
					}
				}
			}

			// The first way round, what only the others race on, and then the roads that are always shut:
			// the town goes on along those too.
			const std::vector<const Track*> tracks = sink.Others;
			sink.Others.push_back(&track); // To those it is one of them.
			std::deque<Placer> others;
			std::vector<Way> ways;

			for (int pi = 0; pi < track.GetPathCount(); ++pi)
			{
				ways.push_back({ P, std::shared_ptr<const TrackPath>(std::shared_ptr<void>(), &track.GetPath(pi)) });
			}

			for (const Track* other : tracks)
			{
				Placer& own = others.emplace_back(Placer{ *other, sink, Rng(seed + 1009u * static_cast<std::uint32_t>(others.size() + 1)), {} });

				for (int pi = 0; pi < other->GetPathCount(); ++pi)
				{
					for (TrackPath& part : PartsAwayFrom(ways, other->GetPath(pi)))
					{
						ways.push_back({ own, std::make_shared<const TrackPath>(std::move(part)) });
					}
				}
			}

			for (int pi = track.GetPathCount(); pi < track.GetRoadCount(); ++pi)
			{
				for (TrackPath& part : PartsAwayFrom(ways, track.GetPath(pi)))
				{
					ways.push_back({ P, std::make_shared<const TrackPath>(std::move(part)), true });
				}
			}

			for (std::size_t k = 0; k < ways.size(); ++k)
			{
				if (ways[k].Path->Closed)
				{
					Overpasses(ways[k].P, *ways[k].Path, seed + 77u + static_cast<std::uint32_t>(k));
				}
			}

			Grandstands(P);

			for (const Way& way : ways)
			{
				if (way.Path->Closed)
				{
					LayOutRoad(way.P, *way.Path);
				}
			}

			for (const Way& way : ways)
			{
				DressRoad(way.P, *way.Path);
			}

			for (const Way& way : ways)
			{
				if (!way.Shut)
				{
					StreetLife(way.P, *way.Path);
				}
			}

			P.Counts.Props += BuildLife(track, sink, seed + 501u);

			for (const Way& way : ways)
			{
				if (way.Path->Closed)
				{
					Hoardings(way.P, *way.Path);
				}
			}

			for (const Placer& own : others)
			{
				P.Counts.Props += own.Counts.Props;
				P.Counts.Lights += own.Counts.Lights;
			}
		}

		void SignRoute(Placer& P)
		{
			const Track& track = P.T;
			PropSink& sink = P.S;

			// The start gantry and corner chevrons on the main loop.
			const TrackPath& main = track.Main();
			{
				const TrackSample& s = main.Samples[0];
				Gantry(sink, s.Position + s.Forward * 6.0f, glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)), s.HalfWidth + 2.0f, 7.0f, EnvAccent,
					true);
				const glm::vec3 ahead = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
				const glm::vec3 across = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z));

				for (const float x : { -0.5f, 0.5f })
				{
					for (const float z : { -1.0f, 1.0f })
					{
						ScreenOn(sink, s.Position + s.Forward * 6.0f + across * x * s.HalfWidth + ahead * z * 0.4f + glm::vec3(0, 12.0f, 0), ahead * z, 4.6f, 2.3f, x < 0.0f ? 3 : 0);
					}
				}
			}

			for (int pi = 0; pi < track.GetPathCount(); ++pi)
			{
				const TrackPath& path = track.GetPath(pi);
				const int n = static_cast<int>(path.Samples.size());
				const auto at = [&](int i) -> const TrackSample& { return path.Samples[static_cast<std::size_t>(path.Closed ? ((i % n) + n) % n : std::clamp(i, 0, n - 1))]; };
				const auto level = [](const glm::vec3& v) { return glm::normalize(glm::vec3(v.x, 0.0f, v.z)); };
				constexpr float Bent = 1.0f / 330.0f;
				int begin = 0;

				// From a straight, so that no bend is cut in two at the seam.
				while (path.Closed && begin < n && std::abs(at(begin).Curvature) > Bent * 0.5f)
				{
					++begin;
				}

				int clearFrom = begin - 1000; // Signs for the next bend stand past this one.

				for (int i = begin; i < begin + n; ++i)
				{
					if (std::abs(at(i).Curvature) < Bent)
					{
						continue;
					}

					// One bend, across short straights in it.
					const float turn = at(i).Curvature > 0.0f ? 1.0f : -1.0f;
					float angle = 0.0f;
					float tightest = 0.0f;
					int last = i;

					for (int k = i; k < begin + n && k - last < 9; ++k)
					{
						const float bent = at(k).Curvature * turn;

						if (bent > Bent)
						{
							angle += bent * path.Spacing;
							tightest = std::max(tightest, bent);
							last = k;
						}
						else if (bent < -Bent)
						{
							break;
						}
					}

					const int first = i;
					i = last;

					if (angle < 0.3f)
					{
						continue;
					}

					const bool sharp = tightest > 1.0f / 95.0f || angle > 1.2f;
					const float side = -turn; // The outside.
					const float every = std::clamp(angle > 0.0f ? static_cast<float>(last - first) * path.Spacing / (angle * 9.0f) : 12.0f, 9.0f, 20.0f);
					float since = every;

					for (int k = first - 5; k <= last - 2; ++k)
					{
						since += path.Spacing;
						const TrackSample& s = at(k);

						if (since < every || (s.Flags & TrackGap) || (s.Flags & (side > 0.0f ? TrackNoWallRight : TrackNoWallLeft)))
						{
							continue;
						}

						const bool inside = (s.Flags & TrackTunnel) != 0;
						const glm::vec3 across = level(s.Right);
						glm::vec3 p = s.Position + across * side * (s.HalfWidth + (inside ? 0.05f : 1.15f));
						p.y = s.Position.y + s.Right.y * side * s.HalfWidth;

						if (!inside && (!P.Off(p, 0.8f) || !P.Off(p + across * side, 1.4f)))
						{
							continue;
						}

						// It looks at who comes round the bend, not at the wall opposite.
						const glm::vec3 facing = inside ? -across * side : level(at(k - 22).Position - p); // Flat on the wall in a tunnel.

						if (!inside)
						{
							// Turned like that, its near end must still keep out of the road.
							p += across * side * std::max((sharp ? 1.6f : 1.15f) * std::abs(glm::dot(glm::cross(facing, glm::vec3(0, 1, 0)), across)) - 0.75f, 0.0f);
						}

						if (!Put(sink, TurnBoardName(turn, sharp, inside), p, YawOf(facing)))
						{
							TurnBoard(sink.Flat(p), p, facing, turn, sharp, inside);
						}

						++P.Counts.Props;
						since = 0.0f;
					}

					// And word of it before: on both sides, twice when there is room.
					for (const int ahead : { 38, 78 })
					{
						const int k = first - ahead;

						if (k < clearFrom + 6 || (at(k).Flags & (TrackGap | TrackTunnel)))
						{
							continue;
						}

						for (const float where : { -1.0f, 1.0f })
						{
							// A few places to try: shortcuts and lamps are in the way of some.
							for (const int off : { 0, 4, -4, 8 })
							{
								const TrackSample& s = at(k + off);
								const glm::vec3 across = level(s.Right);
								glm::vec3 p = s.Position + across * where * (s.HalfWidth + 2.7f);

								if ((s.Flags & (TrackTunnel | TrackGap | (where > 0.0f ? TrackNoWallRight : TrackNoWallLeft))) || !P.Off(p, 1.4f) || !P.Off(p + across * where * 1.4f, 1.4f) || !P.Free(p, 0.4f))
								{
									continue;
								}

								const glm::vec3 facing = level(at(k + off - 30).Position - p);
								const int bend = Nearest(Bends, angle);

								if (!Put(sink, BendSignName(turn, bend), p, YawOf(facing)))
								{
									BendSign(sink.Flat(p), p, facing, turn, Bends[bend]);
								}

								++P.Counts.Props;
								break;
							}
						}
					}

					clearFrom = last;
				}
			}
		}

	} // namespace

	PropCounts ScatterProps(const Track& track, PropSink& sink, std::uint32_t seed, bool place, bool route)
	{
		Placer P{ track, sink, Rng(seed), {} };
		const TrackTheme& theme = track.GetTheme();
		const bool night = theme.Night;
		sink.Board = [&sink](const glm::vec3& centre, const glm::vec3& facing, float halfWidth, float halfHeight, int ad)
		{ Printed(sink.Sign(centre), ad, centre + facing * 0.38f, facing, halfWidth, halfHeight); };

		if (route)
		{
			for (const TrackSplit& split : track.GetSplits())
			{
				Splitter(sink, split, night);
			}

			P.Counts.Props += BuildSetPieces(track, sink) + DressByways(track, sink);
		}

		if (place)
		{
			P.Counts.Props += BuildLandmarks(track, sink);
			std::vector<const Track*> tracks = sink.Others;
			tracks.push_back(&track);

			for (const Track* each : tracks)
			{
				KeepClear(P, *each);
			}

			ScatterPlace(P, seed);
		}

		if (route)
		{
			SignRoute(P);
		}

		return P.Counts;
	}

	std::vector<PropModel> GetPropModels(const TrackTheme& theme)
	{
		std::vector<PropModel> out;
		const Scenery kind = theme.Kind;
		const bool town = kind == Scenery::City || kind == Scenery::Eastern;
		const auto one = [&](const std::string& name, std::function<void(PropSink&, const glm::vec3&)> make) { out.push_back({ name, std::move(make), 0 }); };
		const auto some = [&](const std::string& name, int count, const std::function<void(PropSink&, const glm::vec3&, int)>& make)
		{
			for (int k = 0; k < count; ++k)
			{
				out.push_back({ name + " " + std::to_string(k + 1), [make, k](PropSink& s, const glm::vec3& at) { make(s, at, k); }, k });
			}
		};
		const auto trees = [&](const std::string& name, int leaf, float width)
		{ some(name, TreeModels, [leaf, width](PropSink& s, const glm::vec3& at, int) { RoundTree(s, at, 8.0f, leaf, width); }); };
		const auto rocks = [&]
		{
			some("Rock", RockModels,
				[](PropSink& s, const glm::vec3& at, int k)
				{
					Rng rng(static_cast<std::uint32_t>(k) * 53u + 9u);
					Rock(s, at, 2.0f, rng, EnvRock);
				});
		};
		const auto containers = [&] { some("Container", 5, [](PropSink& s, const glm::vec3& at, int k) { Container(s, at, 0.0f, EnvContainer0 + k); }); };

		some("Grandstand", 4, [](PropSink& s, const glm::vec3& at, int k) { Grandstand(s, at, 0.0f, static_cast<std::uint32_t>(k)); });
		some("Billboard", SignAdCount, [night = theme.Night](PropSink& s, const glm::vec3& at, int k) { Billboard(s, at, 0.0f, k, 6.0f, night); });
		one("Bench", [](PropSink& s, const glm::vec3& at) { Bench(s, at, 0.0f); });

		if (HasStreets(kind) || kind == Scenery::Harbor || kind == Scenery::Refinery)
		{
			some("Screen Mast", ScreenCount, [](PropSink& s, const glm::vec3& at, int k) { ScreenMast(s, at, 0.0f, k, 7.0f, 6.0f); });
		}

		if (const LampLook look = LampFor(theme); look.Spacing > 0.0f)
		{
			one("Street Lamp", [look](PropSink& s, const glm::vec3& at) { StreetLamp(s, at, 0.0f, look); });
		}

		if (HasStreets(kind) && kind != Scenery::Italian && kind != Scenery::Tropical)
		{
			one("Side Street Lamp", [kind](PropSink& s, const glm::vec3& at) { SideLamp(s, at, 0.0f, kind == Scenery::Eastern ? EnvSodium : EnvLampHead); });
		}

		if (town || kind == Scenery::Italian)
		{
			one("Bus Shelter", [](PropSink& s, const glm::vec3& at) { Shelter(s, at, 0.0f); });

			for (int k = 0; k < static_cast<int>(std::size(StreetThings)); ++k)
			{
				one(StreetThings[k], [k](PropSink& s, const glm::vec3& at) { StreetThing(s, at, 0.0f, k + 1); });
			}
		}

		if (town)
		{
			one("Traffic Light", [](PropSink& s, const glm::vec3& at) { TrafficLight(s, at, 0.0f); });
		}

		for (const LocalPlace& place : LocalPlacesOf(kind))
		{
			for (std::uint32_t k = 0; k < PlaceModels; ++k)
			{
				one(PlaceName(place, k), [build = place.Build, k](PropSink& s, const glm::vec3& at) { build(s, at, 0.0f, k); });
			}
		}

		// Trees in the parks of any of them.
		trees("Tree", EnvLeaf, 1.0f);
		trees("Blossom Tree", EnvBlossom, 1.1f);

		switch (kind)
		{
		case Scenery::City:
			trees("Street Tree", EnvLeaf, 0.8f);
			break;
		case Scenery::Harbor:
			containers();
			one("Crane", [](PropSink& s, const glm::vec3& at) { Crane(s, at, 0.0f, 28.0f); });
			break;
		case Scenery::Canyon:
			rocks();
			one("Cactus", [](PropSink& s, const glm::vec3& at) { Cactus(s, at, 4.5f, 0.0f); });
			some("Butte", static_cast<int>(std::size(ButteShapes)),
				[](PropSink& s, const glm::vec3& at, int k)
				{
					Rng rng(static_cast<std::uint32_t>(k) * 31u + 7u);
					Mesa(s, at, 6.0f, 6.0f * ButteShapes[k], rng);
				});
			break;
		case Scenery::Alpine:
		case Scenery::Forest:
		{
			const bool snow = kind == Scenery::Alpine;
			rocks();
			some("Pine", TreeModels, [snow](PropSink& s, const glm::vec3& at, int) { Pine(s, at, 11.0f, snow, EnvLeafDark); });
			some("Tall Pine", TreeModels, [snow](PropSink& s, const glm::vec3& at, int) { Pine(s, at, 18.0f, snow, EnvLeafDark); });
			one(snow ? "Snowy Chalet" : "Chalet", [snow](PropSink& s, const glm::vec3& at) { Chalet(s, at, 0.0f, snow); });
			one("Log Pile", [](PropSink& s, const glm::vec3& at) { LogPile(s, at, 0.0f); });
			break;
		}
		case Scenery::Eastern:
			one("Pagoda", [](PropSink& s, const glm::vec3& at) { Pagoda(s, at, 0.0f, 7.0f, 5); });
			break;
		case Scenery::Tropical:
			some("Palm", TreeModels, [](PropSink& s, const glm::vec3& at, int k) { Palm(s, at, 11.0f, 0.08f + 0.07f * static_cast<float>(k), 0.0f); });
			one("Hut", [](PropSink& s, const glm::vec3& at) { Hut(s, at, 0.0f); });
			break;
		case Scenery::Refinery:
			containers();

			for (const bool rusty : { false, true })
			{
				some(rusty ? "Rusty Tank" : "Tank", static_cast<int>(std::size(TankShapes)), [rusty](PropSink& s, const glm::vec3& at, int k) { Tank(s, at, 9.0f, 9.0f * TankShapes[k], rusty); });
			}

			some("Scrap Stack", 6, [](PropSink& s, const glm::vec3& at, int k) { ScrapStack(s, at, 0.0f, static_cast<std::uint32_t>(k)); });
			some("Coal Heap", 3, [](PropSink& s, const glm::vec3& at, int k) { CoalHeap(s, at, 0.0f, static_cast<std::uint32_t>(k)); });
			some("Factory", static_cast<int>(std::size(FactorySizes)), [](PropSink& s, const glm::vec3& at, int k) { Factory(s, at, 0.0f, static_cast<std::size_t>(k)); });
			one("Pumpjack", [](PropSink& s, const glm::vec3& at) { Pumpjack(s, at, 0.0f); });
			one("Cooling Tower", [](PropSink& s, const glm::vec3& at) { CoolingTower(s, at, 15.0f, 43.0f); });
			one("Pylon", [](PropSink& s, const glm::vec3& at) { Pylon(s, at, 0.0f, 34.0f); });
			one("Flare Stack", [](PropSink& s, const glm::vec3& at) { FlareStack(s, at, 38.0f); });
			one("Foundry", [](PropSink& s, const glm::vec3& at) { Foundry(s, at, 0.0f); });
			one("Magnet Crane", [](PropSink& s, const glm::vec3& at) { ScrapCrane(s, at, 0.0f); });
			break;
		case Scenery::Italian:
			trees("Wide Tree", EnvLeaf, 1.3f);
			some("Cypress", TreeModels, [](PropSink& s, const glm::vec3& at, int) { Cypress(s, at, 12.0f); });
			break;
		case Scenery::Freeway:
			break;
		}

		// Every house that can stand in the rows, once.
		std::set<std::string> have;
		const auto house = [&](float w, float d, float h, int style, bool shops, Roof top, int swatch)
		{
			if (const std::string name = BuildingName(w, d, h, style, shops); have.insert(name).second)
			{
				one(name, [=](PropSink& s, const glm::vec3& at) { Building(s, at, 0.0f, w, d, h, style, top, swatch, shops); });
			}
		};

		for (const BuildingRow& row : RowsFor(kind))
		{
			for (const int style : row.Styles)
			{
				for (std::size_t step = 0; step < std::size(BlockHeights); ++step)
				{
					// As Buildings picks them: some are taller than their row, and all of them downtown.
					const float tallest = row.MaxH * 1.6f * (town || kind == Scenery::Freeway ? 1.45f : 1.0f);

					if (step >= static_cast<std::size_t>(Nearest(BlockHeights, row.MinH)) && step <= static_cast<std::size_t>(Nearest(BlockHeights, tallest)))
					{
						for (const glm::vec2& ground : BlockGrounds[step % 2])
						{
							house(ground.x, ground.y, BlockHeights[step], style, HasShops(kind, row), row.Top, row.Swatch);
						}
					}
				}
			}
		}

		// And beyond them (BuildBackdrop).
		if (town || kind == Scenery::Freeway || kind == Scenery::Harbor)
		{
			for (int step = 0; step < static_cast<int>(std::size(FarHeights)); ++step)
			{
				for (const int style : { 0, 1, 3, 4, 5, 6 })
				{
					if (kind == Scenery::Eastern ? step < 5 || (style != 1 && style != 3) : style != 1 && style != 3)
					{
						house(FarGrounds[step % 2].x, FarGrounds[step % 2].y, FarHeights[step], style, false, Roof::Flat, EnvRoofDark);
					}
				}
			}
		}

		if (kind == Scenery::Italian)
		{
			for (const float h : { 8.0f, 12.0f })
			{
				house(9.0f, 10.0f, h, 2, false, Roof::Hip, EnvRoofTerracotta);
				house(13.0f, 10.0f, h, 2, false, Roof::Hip, EnvRoofTerracotta);
			}

			house(6.0f, 6.0f, 26.0f, 2, false, Roof::Hip, EnvRoofTerracotta);
		}

		// The signs of a road's bends.
		for (const float turn : { -1.0f, 1.0f })
		{
			const glm::vec3 front(0.0f, 0.0f, -1.0f);

			for (const bool sharp : { false, true })
			{
				for (const bool inside : { false, true })
				{
					out.push_back({ TurnBoardName(turn, sharp, inside), [=](PropSink& s, const glm::vec3& at) { TurnBoard(s.Flat(at), at, front, turn, sharp, inside); }, 0, true });
				}
			}

			for (int bend = 0; bend < static_cast<int>(std::size(Bends)); ++bend)
			{
				out.push_back({ BendSignName(turn, bend), [=](PropSink& s, const glm::vec3& at) { BendSign(s.Flat(at), at, front, turn, Bends[bend]); }, 0, true });
			}
		}

		return out;
	}

	void BuildRoadside(Scenery kind, int variant, PropSink& sink)
	{
		Rng R(static_cast<std::uint32_t>(variant * 7717 + static_cast<int>(kind) * 131 + 5));
		const glm::vec3 none(0.0f);
		const auto spot = [&](float near, float far) { return glm::vec3(R.Range(near, far), 0.0f, R.Range(-11.0f, 11.0f)); };
		constexpr float ToRoad = glm::half_pi<float>(); // The front (-Z) turned to -X.

		// Tufts and shrubs along the edge, whatever grows there.
		for (int k = 0; k < 14; ++k)
		{
			Tuft(sink, spot(0.8f, 12.0f), R.Range(0.5f, 1.1f), kind == Scenery::Canyon || kind == Scenery::Refinery || kind == Scenery::Harbor);
		}

		switch (kind)
		{
		case Scenery::Alpine:
		case Scenery::Forest:
			for (int k = 0; k < 12; ++k)
			{
				const glm::vec3 p = spot(k < 4 ? 3.0f : 9.0f, k < 4 ? 9.0f : 62.0f);
				kind == Scenery::Alpine || k % 3 ? Pine(sink, p, R.Range(9.0f, 17.0f), kind == Scenery::Alpine, EnvLeafDark) : RoundTree(sink, p, R.Range(7.0f, 11.0f), EnvLeaf);
			}

			Rock(sink, spot(2.5f, 8.0f), R.Range(0.8f, 1.8f), R, EnvRock);

			if (variant % 3 == 0)
			{
				Chalet(sink, { 17.0f, 0.0f, 0.0f }, ToRoad + glm::pi<float>(), kind == Scenery::Alpine);
			}
			else if (variant % 3 == 1 && kind == Scenery::Forest)
			{
				LogPile(sink, { 7.0f, 0.0f, 0.0f }, ToRoad);
			}

			break;
		case Scenery::Canyon:
			for (int k = 0; k < 4; ++k)
			{
				const glm::vec3 p = spot(4.0f, 45.0f);
				Cactus(sink, p, R.Range(3.0f, 6.0f), R.Range(0.0f, 6.0f));
				Rock(sink, spot(3.0f, 40.0f), R.Range(0.8f, 3.4f), R, EnvRock);
			}

			if (variant % 2 == 0)
			{
				Mesa(sink, { R.Range(70.0f, 150.0f), 0.0f, 0.0f }, R.Range(14.0f, 30.0f), R.Range(25.0f, 60.0f), R);
			}

			break;
		case Scenery::Tropical:
			for (int k = 0; k < 6; ++k)
			{
				Palm(sink, spot(k < 2 ? 2.5f : 7.0f, k < 2 ? 5.0f : 45.0f), R.Range(8.0f, 13.0f), R.Range(0.05f, 0.22f), R.Range(0.0f, 6.0f));
				Bush(sink, spot(2.0f, 20.0f), R.Range(0.8f, 1.8f), EnvLeaf);
			}

			if (variant % 2 == 0)
			{
				Building(sink, { 18.0f, 0.0f, 0.0f }, ToRoad, 16.0f, 12.0f, variant % 4 == 0 ? 8.0f : 12.0f, 2, Roof::Hip, EnvRoofTerracotta);
			}

			break;
		case Scenery::Italian:
			for (int k = 0; k < 4; ++k)
			{
				Cypress(sink, { 3.0f, 0.0f, -9.0f + 6.0f * static_cast<float>(k) }, R.Range(8.0f, 11.0f));
			}

			for (int k = 0; k < 5; ++k)
			{
				RoundTree(sink, spot(12.0f, 60.0f), R.Range(4.0f, 7.0f), EnvLeafLight);
			}

			if (variant % 2 == 0)
			{
				Building(sink, { 17.0f, 0.0f, 0.0f }, ToRoad, 16.0f, 12.0f, 9.0f + 2.0f * static_cast<float>(variant), 2, Roof::Hip, EnvRoofTerracotta);
			}

			break;
		case Scenery::Refinery:
			switch (variant % 3)
			{
			case 0:
				Foundry(sink, { 13.0f, 0.0f, 0.0f }, ToRoad);
				break;
			case 1:
				for (int k = 0; k < 9; ++k)
				{
					ScrapStack(sink, { 3.5f + 3.6f * static_cast<float>(k / 3), 0.0f, -8.0f + 8.0f * static_cast<float>(k % 3) }, R.Range(-0.2f, 0.2f), static_cast<std::uint32_t>(k + variant * 11));
				}

				break;
			default:
				Tank(sink, { 14.0f, 0.0f, 0.0f }, 9.0f, R.Range(9.0f, 14.0f), variant == 2);
				break;
			}

			if (variant == 4)
			{
				CoolingTower(sink, { 75.0f, 0.0f, 0.0f }, 15.0f, 44.0f);
			}

			if (variant == 1)
			{
				FlareStack(sink, { 42.0f, 0.0f, 0.0f }, 34.0f);
			}

			break;
		case Scenery::Harbor:
			for (int k = 0; k < 6; ++k)
			{
				for (int high = R.Int(1, 4); high > 0; --high)
				{
					Container(sink, { 4.0f + 3.2f * static_cast<float>(k % 3), 2.6f * static_cast<float>(high - 1), k < 3 ? -6.4f : 6.4f }, 0.0f, EnvContainer0 + R.Int(0, 4));
				}
			}

			if (variant % 3 == 0)
			{
				Crane(sink, { 34.0f, 0.0f, 0.0f }, ToRoad, 28.0f);
			}
			else
			{
				Building(sink, { 32.0f, 0.0f, 0.0f }, ToRoad, 21.0f, 16.0f, R.Range(10.0f, 24.0f), 1, Roof::Flat, EnvRoofDark);
			}

			break;
		default:
			break;
		}
	}

	void BuildBackdrop(const Track& track, PropSink& sink, const glm::vec2& origin, const glm::vec2& size)
	{
		const TrackTheme& theme = track.GetTheme();
		Rng rng(theme.Seed * 977u + 5u);
		const Scenery kind = theme.Kind;
		const auto house = [&sink](const glm::vec3& p, float yaw, float height, int style)
		{
			const int step = Nearest(FarHeights, height);
			Building(sink, p, yaw, FarGrounds[step % 2].x, FarGrounds[step % 2].y, FarHeights[step], style, Roof::Flat, EnvRoofDark);
			return FarHeights[step];
		};

		const bool town = kind == Scenery::City || kind == Scenery::Freeway || kind == Scenery::Eastern || kind == Scenery::Harbor;
		const bool green = kind == Scenery::Forest || kind == Scenery::Alpine || kind == Scenery::Tropical || kind == Scenery::Italian;

		// Beyond what lines the road the land goes on: the town in blocks, the country in woods.
		if (town || green)
		{
			const float step = town ? 66.0f : 19.0f;

			for (float x = origin.x + step; x < origin.x + size.x - step; x += step)
			{
				for (float z = origin.y + step; z < origin.y + size.y - step; z += step)
				{
					glm::vec3 p(x + rng.Range(-0.2f, 0.2f) * step, 0.0f, z + rng.Range(-0.2f, 0.2f) * step);
					const float wild = Bumps(glm::vec3(p.x, 3.0f, p.z) / (town ? 260.0f : 95.0f)) + 0.35f * Bumps(glm::vec3(p.x, 9.0f, p.z) / 31.0f);

					if (town ? wild < -0.45f : wild < (kind == Scenery::Forest ? -0.12f : kind == Scenery::Alpine ? 0.05f : 0.24f))
					{
						continue;
					}

					if (!sink.Clear(p, town ? 118.0f : kind == Scenery::Forest || kind == Scenery::Alpine ? 78.0f : 60.0f))
					{
						continue;
					}

					p.y = sink.Ground(p.x, p.z);

					if (green)
					{
						// Seen from far off: a trunk and two or three tiers.
						if (kind == Scenery::Alpine && p.y > 95.0f)
						{
							continue;
						}

						FlatMesh& m = sink.Flat(p);
						const float h = rng.Range(8.0f, 17.0f);
						const int leaf = rng.Range(0.0f, 1.0f) < 0.6f ? EnvLeafDark : EnvLeaf;

						if (kind == Scenery::Forest || kind == Scenery::Alpine)
						{
							m.Cone(p + glm::vec3(0, h * 0.08f, 0), { 0, 1, 0 }, h * 0.23f, h * 0.07f, h * 0.42f, 6, leaf);
							m.Cone(p + glm::vec3(0, h * 0.4f, 0), { 0, 1, 0 }, h * 0.16f, 0.0f, h * 0.6f, 6, leaf);
						}
						else
						{
							const float w = h * rng.Range(0.3f, 0.45f);
							m.Cone(p + glm::vec3(0, h * 0.12f, 0), { 0, 1, 0 }, w * 0.6f, w, h * 0.2f, 7, leaf);
							m.Cone(p + glm::vec3(0, h * 0.32f, 0), { 0, 1, 0 }, w, w * 0.35f, h * 0.36f, 7, leaf);
						}

						continue;
					}

					float high = p.y;
					float low = p.y;

					for (const float dx : { -14.0f, 14.0f })
					{
						for (const float dz : { -14.0f, 14.0f })
						{
							high = std::max(high, sink.Ground(p.x + dx, p.z + dz));
							low = std::min(low, sink.Ground(p.x + dx, p.z + dz));
						}
					}

					if (high - low > 7.0f)
					{
						continue;
					}

					p.y = high;
					const int styles[] = { 0, 4, 5, 6 };
					const int low3[] = { 3, 3, 1, 5 };
					const bool shed = kind == Scenery::Harbor;
					const float tall = shed ? rng.Range(8.0f, 16.0f) : rng.Range(12.0f, 30.0f) + std::max(wild, 0.0f) * (kind == Scenery::City ? 90.0f : 40.0f);
					house(p, 0.0f, tall, kind == Scenery::Eastern ? low3[rng.Int(0, 3)] : styles[rng.Int(0, 3)]);
				}
			}
		}

		if (!town)
		{
			return;
		}

		// A downtown skyline inside the rim of the land: towers bunched into a couple of districts,
		// thinning out between.
		const glm::vec2 centre = origin + size * 0.5f;
		const float district0 = rng.Range(0.0f, 6.28f);
		const int count = 150;

		for (int i = 0; i < count; ++i)
		{
			const float a = glm::two_pi<float>() * (static_cast<float>(i) + rng.Range(-0.4f, 0.4f)) / static_cast<float>(count);
			const float core = std::pow(0.5f + 0.5f * std::cos((a - district0) * 2.0f), 3.0f);
			const glm::vec2 d(std::cos(a), std::sin(a));
			const float rim = std::min(size.x * 0.5f / std::max(std::abs(d.x), 1e-3f), size.y * 0.5f / std::max(std::abs(d.y), 1e-3f));
			const glm::vec2 at = centre + d * rim * rng.Range(0.74f, 0.95f);
			const glm::vec3 p(at.x, sink.Ground(at.x, at.y), at.y);
			const float w = rng.Range(20.0f, 38.0f);

			if (!sink.Clear(p, w + 20.0f))
			{
				continue;
			}

			const float tall = rng.Range(34.0f, 80.0f) + core * rng.Range(40.0f, 190.0f);
			const int tower[] = { 0, 4, 5, 6, 0 };
			const float h = house(p, a, tall, tower[rng.Int(0, 4)]);

			if (theme.Night && h > 90.0f)
			{
				sink.Flat(p).Box(p + glm::vec3(0, h + 5.0f, 0), { 0.6f, 0.6f, 0.6f }, glm::mat3(1.0f), EnvBeacon);
			}
		}
	}

} // namespace TakedownRush
