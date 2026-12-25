#include "Tools/Bake/Generators/SetPieceModels.h"

#include "Engine/Systems/Renderer/Runtime/SculptMesh.h"
#include "Tools/Bake/Generators/SceneryProps.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>
#include <span>
#include <string>

namespace TakedownRush
{

	namespace
	{

		namespace Sculpt = Engine::Sculpt;

		const glm::vec3 Up(0, 1, 0);
		constexpr float Pi = glm::pi<float>();

		glm::mat3 About(const glm::vec3& axis, float angle) { return glm::mat3(glm::rotate(glm::mat4(1.0f), angle, axis)); }

		void Beam(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, float radius, int swatch, int sides = 8)
		{
			const glm::vec3 d = b - a;

			if (const float length = glm::length(d); length > 1e-3f)
			{
				m.Cylinder((a + b) * 0.5f, d / length, radius, length * 0.5f, sides, swatch, swatch, true);
			}
		}

		// A smooth quad whose corners lie on `side` of an edge between two colours: cut where that is
		// zero, not along the cells. `swatch` gives a piece's colour from its middle, normal and side.
		void CutQuad(FlatMesh& m, const std::array<glm::vec3, 4>& p, const std::array<glm::vec3, 4>& n, const std::array<float, 4>& side,
			const std::function<int(const glm::vec3& at, const glm::vec3& normal, bool above)>& swatch)
		{
			const auto colour = [&](std::span<const glm::vec3> at, std::span<const glm::vec3> out, bool above)
			{
				glm::vec3 middle(0.0f), normal(0.0f);

				for (std::size_t k = 0; k < at.size(); ++k)
				{
					middle += at[k] / static_cast<float>(at.size());
					normal += out[k];
				}

				return swatch(middle, glm::normalize(normal), above);
			};
			const auto below = std::count_if(side.begin(), side.end(), [](float d) { return d < 0.0f; });

			if (below == 0 || below == 4)
			{
				m.QuadSmooth(p, n, colour(p, n, below == 0));
				return;
			}

			for (const float keep : { 1.0f, -1.0f })
			{
				std::vector<glm::vec3> at, out;

				for (std::size_t k = 0; k < 4; ++k)
				{
					const std::size_t next = (k + 1) % 4;

					if (side[k] * keep >= 0.0f)
					{
						at.push_back(p[k]);
						out.push_back(n[k]);
					}

					if ((side[k] < 0.0f) != (side[next] < 0.0f))
					{
						const float t = side[k] / (side[k] - side[next]);
						at.push_back(glm::mix(p[k], p[next], t));
						out.push_back(glm::normalize(glm::mix(n[k], n[next], t)));
					}
				}

				if (at.size() < 3)
				{
					continue;
				}

				const int one = colour(at, out, keep > 0.0f);

				for (std::size_t k = 1; k + 1 < at.size(); k += 2)
				{
					const std::size_t last = std::min(k + 2, at.size() - 1);
					m.QuadSmooth({ at[0], at[k], at[k + 1], at[last] }, { out[0], out[k], out[k + 1], out[last] }, one);
				}
			}
		}

		void Sculpted(FlatMesh& m, const Sculpt::Shape& shape, float cell, const std::function<int(const glm::vec3& at, const glm::vec3& normal)>& swatch,
			const std::function<float(const glm::vec3& at)>& edge = {})
		{
			const Sculpt::Skin skin = Sculpt::MakeSkin(shape, cell);

			for (std::size_t q = 0; q + 3 < skin.Quads.size(); q += 4)
			{
				std::array<glm::vec3, 4> p, n;
				std::array<float, 4> side{};

				for (std::size_t k = 0; k < 4; ++k)
				{
					p[k] = skin.Positions[skin.Quads[q + k]];
					n[k] = skin.Normals[skin.Quads[q + k]];
					side[k] = edge ? edge(p[k]) : 1.0f;
				}

				CutQuad(m, p, n, side, [&](const glm::vec3& at, const glm::vec3& normal, bool) { return swatch(at, normal); });
			}
		}

		void Ball(FlatMesh& m, const glm::vec3& at, const glm::vec3& radii, int swatch, int around = 14)
		{
			const auto point = [&](int i, int k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(around);
				const float b = Pi * static_cast<float>(k) / static_cast<float>(around / 2);
				return glm::vec3(std::cos(a) * std::sin(b), std::cos(b), std::sin(a) * std::sin(b));
			};

			for (int k = 0; k < around / 2; ++k)
			{
				for (int i = 0; i < around; ++i)
				{
					const std::array<glm::vec3, 4> n{ point(i, k), point(i + 1, k), point(i + 1, k + 1), point(i, k + 1) };
					m.QuadSmooth({ at + n[0] * radii, at + n[1] * radii, at + n[2] * radii, at + n[3] * radii }, n, swatch);
				}
			}
		}

		// A round tyre on its rim, its axle along X.
		void Wheel(FlatMesh& m, const glm::vec3& at, float radius, float half)
		{
			const float r = radius;
			const float w = half;
			FlatMesh wheel;
			wheel.Lathe({ { r * 0.62f, -w * 0.9f }, { r * 0.86f, -w }, { r * 0.97f, -w * 0.7f }, { r, 0.0f }, { r * 0.97f, w * 0.7f }, { r * 0.86f, w }, { r * 0.62f, w * 0.9f } }, 20, EnvTire);
			wheel.SmoothNormals(60.0f);
			wheel.Lathe({ { 0.02f, -w * 0.55f }, { r * 0.2f, -w * 0.75f }, { r * 0.5f, -w * 0.5f }, { r * 0.63f, -w * 0.92f }, { r * 0.63f, w * 0.92f }, { r * 0.5f, w * 0.5f }, { r * 0.2f, w * 0.75f }, { 0.02f, w * 0.55f } }, 20, EnvMetal);
			m.Append(wheel, glm::translate(glm::mat4(1.0f), at) * glm::rotate(glm::mat4(1.0f), glm::half_pi<float>(), glm::vec3(0, 0, 1)));
		}

		// Wings, tails, propeller blades: a chain of aerofoil sections.
		struct Section
		{
			glm::vec3 Lead{ 0.0f }; // The leading edge; the chord runs back (+Z) from it.
			float Chord = 1.0f;
			float Thick = 0.12f; // Of the chord.
			float Twist = 0.0f;	 // Nose up, radians.
		};

		void Wing(FlatMesh& m, const std::vector<Section>& sections, const glm::vec3& thickness, int top, int bottom, int lead)
		{
			// NACA four digits, a little camber.
			constexpr int Points = 11;
			std::vector<std::vector<glm::vec3>> rings;

			for (const Section& s : sections)
			{
				std::vector<glm::vec3> ring;
				const auto at = [&](float x, float side)
				{
					const float y = 5.0f * s.Thick * (0.2969f * std::sqrt(x) - 0.1260f * x - 0.3516f * x * x + 0.2843f * x * x * x - 0.1036f * x * x * x * x) + 0.0015f;
					const float camber = 0.02f * (1.0f - (2.0f * x - 1.0f) * (2.0f * x - 1.0f));
					const float back = x * std::cos(s.Twist) + (side * y + camber) * std::sin(s.Twist);
					const float high = (side * y + camber) * std::cos(s.Twist) - (x - 0.3f) * std::sin(s.Twist);
					return s.Lead + glm::vec3(0, 0, 1) * back * s.Chord + thickness * high * s.Chord;
				};

				for (int k = 0; k < Points; ++k)
				{
					const float t = static_cast<float>(k) / (Points - 1);
					ring.push_back(at(1.0f - std::sin(t * glm::half_pi<float>()) * 1.0f, 1.0f));
				}

				for (int k = 1; k < Points - 1; ++k)
				{
					const float t = static_cast<float>(k) / (Points - 1);
					ring.push_back(at(1.0f - std::cos(t * glm::half_pi<float>()), -1.0f));
				}

				rings.push_back(std::move(ring));
			}

			FlatMesh wing;
			const int count = static_cast<int>(rings[0].size());

			for (std::size_t s = 0; s + 1 < rings.size(); ++s)
			{
				glm::vec3 middle(0.0f);

				for (const glm::vec3& p : rings[s])
				{
					middle += p / static_cast<float>(count * 2);
				}

				for (const glm::vec3& p : rings[s + 1])
				{
					middle += p / static_cast<float>(count * 2);
				}

				for (int i = 0; i < count; ++i)
				{
					const int j = (i + 1) % count;
					const auto a = static_cast<std::size_t>(i), b = static_cast<std::size_t>(j);
					// Thin at the back: which way is out goes by the side of the wing, not by its middle.
					const bool upper = i < Points - 1;
					const glm::vec3 out = thickness * (upper ? 1.0f : -1.0f) + glm::vec3(0, 0, i >= Points - 4 && i <= Points + 1 ? -0.8f : 0.0f);
					const bool nose = i >= Points - 3 && i <= Points;
					wing.Quad(rings[s][a], rings[s][b], rings[s + 1][b], rings[s + 1][a], nose ? lead : upper ? top : bottom, &out);
				}
			}

			const glm::vec3 outward = glm::normalize(sections.back().Lead - sections[sections.size() - 2].Lead);

			for (int k = 1; k + 1 < count; ++k)
			{
				wing.Tri(rings.back()[0], rings.back()[static_cast<std::size_t>(k)], rings.back()[static_cast<std::size_t>(k + 1)], top, &outward);
			}

			wing.SmoothNormals(48.0f);
			m.Append(wing);
		}

		// A round body along Z from (z, radius, height of its middle) stations, smooth through them.
		struct Tube
		{
			std::vector<glm::vec3> Stations;

			glm::vec3 Middle(float z) const // x: radius, y: height.
			{
				const int last = static_cast<int>(Stations.size()) - 1;
				int k = 0;

				while (k < last - 1 && z > Stations[static_cast<std::size_t>(k + 1)].x)
				{
					++k;
				}

				const auto at = [&](int i) { return Stations[static_cast<std::size_t>(std::clamp(i, 0, last))]; };
				const float t = std::clamp((z - at(k).x) / (at(k + 1).x - at(k).x), 0.0f, 1.0f);
				const auto value = [&](int c)
				{
					const float y0 = at(k - 1)[c], y1 = at(k)[c], y2 = at(k + 1)[c], y3 = at(k + 2)[c];
					const float x0 = k > 0 ? at(k - 1).x : 2.0f * at(k).x - at(k + 1).x;
					const float x3 = k + 2 <= last ? at(k + 2).x : 2.0f * at(k + 1).x - at(k).x;
					const float h = at(k + 1).x - at(k).x;
					const float m1 = (y2 - y0) / (at(k + 1).x - x0) * h;
					const float m2 = (y3 - y1) / (x3 - at(k).x) * h;
					const float t2 = t * t, t3 = t2 * t;
					return (2 * t3 - 3 * t2 + 1) * y1 + (t3 - 2 * t2 + t) * m1 + (3 * t2 - 2 * t3) * y2 + (t3 - t2) * m2;
				};
				return { std::max(value(1), 0.01f), value(2), z };
			}

			// Round from its right side (0), up over the top (pi / 2).
			glm::vec3 At(float z, float a, float lift = 0.0f) const
			{
				const glm::vec3 c = Middle(z);
				return { std::cos(a) * (c.x + lift), c.y + std::sin(a) * (c.x + lift), z };
			}

			glm::vec3 Out(float z, float a) const
			{
				const glm::vec3 across(-std::sin(a), std::cos(a), 0.0f);
				const glm::vec3 along = At(z + 0.02f, a) - At(z - 0.02f, a);
				const glm::vec3 n = glm::normalize(glm::cross(across, along));
				return glm::dot(n, glm::vec3(std::cos(a), std::sin(a), 0.0f)) < 0.0f ? -n : n;
			}

			void Patch(FlatMesh& m, float z0, float z1, float a0, float a1, int swatch, float lift, int nz = 1, int na = 1) const
			{
				for (int i = 0; i < nz; ++i)
				{
					for (int k = 0; k < na; ++k)
					{
						const float za = glm::mix(z0, z1, static_cast<float>(i) / static_cast<float>(nz)), zb = glm::mix(z0, z1, static_cast<float>(i + 1) / static_cast<float>(nz));
						const float aa = glm::mix(a0, a1, static_cast<float>(k) / static_cast<float>(na)), ab = glm::mix(a0, a1, static_cast<float>(k + 1) / static_cast<float>(na));
						m.QuadSmooth({ At(za, aa, lift), At(zb, aa, lift), At(zb, ab, lift), At(za, ab, lift) }, { Out(za, aa), Out(zb, aa), Out(zb, ab), Out(za, ab) }, swatch);
					}
				}
			}
		};

	} // namespace

	FlatMesh SharkMesh()
	{
		static const FlatMesh made = []
		{
			using namespace Sculpt;
			Shape body = Body({ { -3.78f, 0.05f, 0.42f, 0.3f }, { -3.55f, 0.24f, 0.56f, 0.2f }, { -3.15f, 0.44f, 0.71f, 0.08f }, { -2.6f, 0.65f, 0.86f, -0.02f }, { -1.95f, 0.82f, 0.97f, -0.38f },
								  { -1.1f, 0.96f, 1.05f, -0.84f }, { -0.3f, 0.99f, 1.06f, -0.93f }, { 0.6f, 0.9f, 0.95f, -0.86f }, { 1.6f, 0.65f, 0.72f, -0.62f }, { 2.5f, 0.36f, 0.48f, -0.32f },
								  { 3.2f, 0.18f, 0.32f, -0.08f }, { 3.6f, 0.1f, 0.24f, 0.02f } },
				2.15f);
			const Shape jaw = Body({ { -3.28f, 0.1f, -0.82f, -0.94f }, { -3.05f, 0.3f, -0.76f, -1.02f }, { -2.6f, 0.47f, -0.6f, -1.0f }, { -2.0f, 0.6f, -0.35f, -0.94f }, { -1.3f, 0.6f, -0.1f, -0.88f } }, 2.3f);
			const Shape mouth = Blend(Ellipsoid({ 0, -0.34f, -2.7f }, { 0.46f, 0.36f, 0.98f }), Ellipsoid({ 0, -0.38f, -1.9f }, { 0.34f, 0.24f, 0.7f }), 0.2f);
			body = Carve(Blend(body, jaw, 0.22f), mouth, 0.06f);
			body = Blend(body, Fin({ 0, 0.86f, -0.85f }, { 0, 0.84f, 0.65f }, { 0, 2.12f, 0.5f }, { 0, 2.05f, 0.8f }, 0.24f, 0.13f), 0.2f);
			body = Blend(body, Fin({ 0, 0.44f, 2.25f }, { 0, 0.36f, 2.62f }, { 0, 0.8f, 2.6f }, { 0, 0.76f, 2.74f }, 0.08f), 0.06f);
			body = Blend(body, Fin({ 0, 0.1f, 2.95f }, { 0, 0.12f, 3.62f }, { 0, 1.95f, 4.3f }, { 0, 1.85f, 4.62f }, 0.18f, 0.16f), 0.14f);
			body = Blend(body, Fin({ 0, 0.16f, 2.95f }, { 0, 0.14f, 3.6f }, { 0, -1.3f, 3.98f }, { 0, -1.22f, 4.26f }, 0.16f, 0.14f), 0.14f);
			body = Blend(body, Mirrored(Fin({ 0.62f, -0.46f, -1.35f }, { 0.62f, -0.52f, -0.15f }, { 2.6f, -1.12f, 0.25f }, { 2.5f, -1.12f, 0.6f }, 0.24f, 0.17f)), 0.2f);
			body = Blend(body, Mirrored(Fin({ 0.3f, -0.5f, 1.45f }, { 0.28f, -0.48f, 1.95f }, { 0.78f, -0.86f, 1.95f }, { 0.74f, -0.86f, 2.14f }, 0.1f)), 0.08f);
			// Brows, and the gills cut behind the jaw.
			body = Blend(body, Mirrored(Ellipsoid({ 0.45f, 0.52f, -2.92f }, { 0.12f, 0.07f, 0.17f })), 0.12f);

			for (int k = 0; k < 5; ++k)
			{
				body = Carve(body, Mirrored(RoundBox({ 0.96f - 0.012f * static_cast<float>(4 - k), 0.02f, -1.72f + 0.17f * static_cast<float>(k) }, { 0.17f, 0.4f, 0.03f }, About({ 1, 0, 0 }, 0.2f), 0.02f)), 0.05f);
			}

			FlatMesh m;
			body.Distance = [thin = body.Distance](const glm::vec3& p) { return thin(p) - 0.022f; }; // No edge finer than the skin can hold.
			const auto belly = [](float z) { return -0.16f + 0.07f * std::sin(z * 6.1f) + 0.05f * std::sin(z * 13.7f + 1.3f) + (z < -2.0f ? 0.16f * (-2.0f - z) : 0.0f) + (z > 1.0f ? 0.12f * (z - 1.0f) : 0.0f); };
			Sculpted(m, body, 0.058f,
				[&](const glm::vec3& p, const glm::vec3& n)
				{
					const float x = std::abs(p.x);

					if (mouth.Distance(p) < 0.03f)
					{
						return static_cast<int>(EnvFlesh);
					}

					if (p.z > -1.85f && p.z < -0.9f && std::abs(p.y) < 0.46f && x > 0.5f && std::abs(n.x) < 0.62f && std::abs(n.z) > 0.55f)
					{
						return static_cast<int>(EnvSharkDark); // Down in the gills.
					}

					// Grey above, white below; the line between wanders.
					const float line = belly(p.z);
					const bool fin = x > 1.05f || p.z > 3.05f || p.y > 1.1f;

					if (fin ? n.y < -0.62f && x > 1.05f : p.y < line && n.y < 0.3f)
					{
						return x > 2.25f ? static_cast<int>(EnvSharkDark) : static_cast<int>(EnvSharkBelly);
					}

					return static_cast<int>(EnvSharkSkin);
				},
				[&](const glm::vec3& p) { return p.y - belly(p.z); });

			for (const float side : { -1.0f, 1.0f })
			{
				Ball(m, { side * 0.5f, 0.42f, -2.9f }, glm::vec3(0.085f), EnvBlackPaint, 16);
				Ball(m, { side * 0.565f, 0.45f, -2.935f }, glm::vec3(0.018f), EnvWhitePaint, 8);
			}

			// Teeth: two rows a jaw, leaning in, each a little different.
			for (int row = 0; row < 2; ++row)
			{
				for (int k = -9; k <= 9; ++k)
				{
					const float a = (static_cast<float>(k) + (row ? 0.5f : 0.0f)) / 9.0f * 1.32f;
					const float in = 1.0f - 0.13f * static_cast<float>(row);
					const float size = (0.26f - 0.09f * std::abs(a) / 1.32f) * (row ? 0.75f : 1.0f) * (0.88f + 0.12f * std::sin(static_cast<float>(k * 7 + row * 3)));
					const glm::vec3 up(std::sin(a) * 0.45f * in, glm::mix(0.13f, 0.02f, std::abs(a) / 1.32f), -2.72f - std::cos(a) * 0.72f * in);
					const glm::vec3 low(std::sin(a) * 0.4f * in, glm::mix(-0.78f, -0.52f, std::abs(a) / 1.32f), -2.6f - std::cos(a) * 0.52f * in);
					m.Cone(up, glm::normalize(glm::vec3(-std::sin(a) * 0.18f, -1.0f, std::cos(a) * 0.22f)), size * 0.3f, 0.004f, size, 8, EnvTooth);
					m.Cone(low, glm::normalize(glm::vec3(-std::sin(a) * 0.15f, 1.0f, std::cos(a) * 0.12f)), size * 0.25f, 0.004f, size * 0.85f, 8, EnvTooth);
				}
			}

			// Caught mid-stroke: the tail swings to one side.
			for (auto& v : m.Vertices())
			{
				const float back = std::max(v.Position.z + 0.4f, 0.0f);
				v.Position.x += 0.035f * back * back;
				v.Normal = glm::normalize(v.Normal - glm::vec3(0, 0, 0.07f * back * v.Normal.x));
			}

			return m;
		}();
		return made;
	}

	FlatMesh AirlinerMesh()
	{
		static const FlatMesh made = []
		{
			FlatMesh p;
			const Tube hull{ { { -17.7f, 0.05f, -0.62f }, { -17.45f, 0.55f, -0.58f }, { -16.8f, 1.12f, -0.46f }, { -15.9f, 1.66f, -0.3f }, { -14.7f, 2.12f, -0.13f }, { -13.2f, 2.42f, -0.02f }, { -11.5f, 2.5f, 0.0f },
				{ 0.0f, 2.5f, 0.0f }, { 9.5f, 2.5f, 0.0f }, { 13.0f, 2.32f, 0.16f }, { 16.5f, 1.78f, 0.6f }, { 19.5f, 1.12f, 1.12f }, { 21.8f, 0.52f, 1.55f }, { 22.6f, 0.24f, 1.68f } } };
			std::vector<float> along;

			for (float z = -17.7f; z < 22.6f; z += z < -14.0f ? 0.25f : z < 4.0f ? 1.1f : 0.5f)
			{
				along.push_back(z);
			}

			along.push_back(22.6f);
			constexpr int Around = 48;

			// Red sweeps up from the belly to the tail, and the faces follow its edge: some of them lie
			// below it at every station, the rest above.
			const auto angle = [](float z, int row)
			{
				const float edge = std::asin(glm::mix(-0.62f, 0.999f, glm::smoothstep(4.0f, 19.0f, z)));
				constexpr int Below = Around / 4;
				return row <= Below ? glm::mix(-glm::half_pi<float>(), edge, static_cast<float>(row) / Below) : glm::mix(edge, glm::half_pi<float>(), static_cast<float>(row - Below) / Below);
			};

			for (std::size_t k = 0; k + 1 < along.size(); ++k)
			{
				for (int i = 0; i < Around; ++i)
				{
					const int row = i % (Around / 2);
					const auto at = [&](float z, int r) { return i < Around / 2 ? angle(z, r) : Pi - angle(z, r); };
					const float za = along[k], zb = along[k + 1];
					const float aa = at(za, row), ab = at(za, row + 1), ba = at(zb, row), bb = at(zb, row + 1);
					p.QuadSmooth({ hull.At(za, aa), hull.At(zb, ba), hull.At(zb, bb), hull.At(za, ab) }, { hull.Out(za, aa), hull.Out(zb, ba), hull.Out(zb, bb), hull.Out(za, ab) }, row < Around / 4 ? EnvAeroRed : EnvAeroWhite);
				}
			}

			Ball(p, { 0, 1.68f, 22.6f }, { 0.24f, 0.24f, 0.2f }, EnvMetalDark);

			for (const float x : { 0.0f, 1.0f })
			{
				const auto side = [&](float a) { return x > 0.5f ? Pi - a : a; };

				// Cabin windows, some blinds down; doors.
				for (int k = 0; k < 44; ++k)
				{
					const float z = -12.4f + 0.56f * static_cast<float>(k);

					if ((z > -12.0f && z < -10.9f) || (z > -1.4f && z < -0.7f) || (z > 10.4f && z < 11.5f))
					{
						continue;
					}

					hull.Patch(p, z - 0.15f, z + 0.15f, side(0.13f), side(0.3f), EnvAeroGrey, 0.012f, 1, 2);
					hull.Patch(p, z - 0.115f, z + 0.115f, side(0.145f), side(0.285f), (k * 7 + static_cast<int>(x) * 3) % 5 == 0 ? EnvMetalDark : EnvWindowWarm, 0.02f, 1, 2);
				}

				for (const float z : { -11.45f, 10.95f })
				{
					hull.Patch(p, z - 0.46f, z + 0.46f, side(-0.3f), side(0.52f), EnvMetalDark, 0.01f, 1, 6);
					hull.Patch(p, z - 0.42f, z + 0.42f, side(-0.28f), side(0.5f), EnvAeroWhite, 0.02f, 1, 6);
					hull.Patch(p, z - 0.1f, z + 0.1f, side(0.18f), side(0.28f), EnvWindowWarm, 0.03f);
				}

				// The windscreen, three panes a side.
				const float panes[][4] = { { -15.95f, -15.3f, 1.12f, 1.5f }, { -15.75f, -15.05f, 0.74f, 1.08f }, { -15.4f, -14.65f, 0.46f, 0.7f } };

				for (const auto& w : panes)
				{
					hull.Patch(p, w[0] - 0.05f, w[1] + 0.05f, side(w[2] - 0.03f), side(w[3] + 0.03f), EnvBlackPaint, 0.012f, 3, 3);
					hull.Patch(p, w[0], w[1], side(w[2]), side(w[3]), EnvGlassDark, 0.025f, 3, 3);
				}

				const float s = x > 0.5f ? -1.0f : 1.0f;
				const glm::vec3 flat(0, 1, 0);
				Wing(p, { { { s * 1.6f, -1.35f, -4.6f }, 8.6f, 0.13f, 0.05f }, { { s * 4.2f, -1.08f, -2.5f }, 6.5f, 0.12f, 0.04f }, { { s * 7.0f, -0.76f, -0.45f }, 4.9f, 0.115f, 0.03f }, { { s * 12.5f, -0.05f, 3.2f }, 3.2f, 0.105f, 0.015f },
							{ { s * 18.0f, 0.68f, 6.9f }, 1.75f, 0.1f }, { { s * 18.75f, 0.95f, 7.5f }, 1.45f, 0.1f }, { { s * 19.15f, 1.55f, 8.0f }, 1.2f, 0.09f }, { { s * 19.45f, 3.1f, 9.0f }, 0.55f, 0.08f } },
					flat, EnvAeroWhite, EnvAeroGrey, EnvMetal);
				// The winglet, red.
				Wing(p, { { { s * 19.12f, 1.62f, 8.02f }, 1.22f, 0.12f }, { { s * 19.48f, 3.2f, 9.02f }, 0.56f, 0.12f } }, { s, 0.25f, 0 }, EnvAeroRed, EnvAeroRed, EnvAeroRed);
				// Slats out in front, flaps down behind.
				Wing(p, { { { s * 3.1f, -1.4f, -3.95f }, 0.9f, 0.16f, -0.35f }, { { s * 6.4f, -1.02f, -1.45f }, 0.75f, 0.16f, -0.35f } }, flat, EnvAeroWhite, EnvAeroGrey, EnvMetal);
				Wing(p, { { { s * 8.2f, -0.82f, -0.1f }, 0.7f, 0.16f, -0.35f }, { { s * 17.4f, 0.4f, 6.1f }, 0.42f, 0.16f, -0.35f } }, flat, EnvAeroWhite, EnvAeroGrey, EnvMetal);
				Wing(p, { { { s * 2.4f, -1.55f, 3.75f }, 1.9f, 0.13f, -0.6f }, { { s * 6.5f, -1.02f, 4.25f }, 1.35f, 0.13f, -0.6f } }, flat, EnvAeroGrey, EnvAeroGrey, EnvAeroGrey);
				Wing(p, { { { s * 7.4f, -0.94f, 4.35f }, 1.25f, 0.13f, -0.6f }, { { s * 13.0f, -0.18f, 6.35f }, 0.9f, 0.13f, -0.6f } }, flat, EnvAeroGrey, EnvAeroGrey, EnvAeroGrey);

				for (const float out : { 4.6f, 9.2f, 12.2f })
				{
					const float back = 3.6f + (out - 4.6f) * 0.32f;
					Sculpted(p, Sculpt::Ellipsoid({ s * out, -1.42f + 0.12f * (out - 4.6f), back + 0.4f }, { 0.17f, 0.24f, 1.35f }), 0.09f, [](const glm::vec3&, const glm::vec3&) { return static_cast<int>(EnvAeroWhite); });
				}

				// The engine: lip, cowl, duct, fan, cone, exhaust.
				const glm::mat4 place = glm::translate(glm::mat4(1.0f), { s * 6.7f, -2.45f, -1.55f }) * glm::rotate(glm::mat4(1.0f), -glm::half_pi<float>(), glm::vec3(1, 0, 0));
				FlatMesh e;
				e.Lathe({ { 1.02f, -1.7f }, { 1.2f, -1.7f }, { 1.36f, -1.1f }, { 1.45f, -0.1f }, { 1.45f, 0.9f }, { 1.38f, 1.6f } }, 40, EnvAeroRed);
				e.Lathe({ { 1.38f, 1.6f }, { 1.33f, 1.86f }, { 1.26f, 1.95f }, { 1.18f, 1.9f }, { 1.13f, 1.7f } }, 40, EnvMetal);
				e.SmoothNormals(55.0f);
				FlatMesh inside;
				inside.Lathe({ { 1.13f, 1.7f }, { 1.12f, 1.2f }, { 1.14f, 0.75f } }, 40, EnvAeroGrey);

				for (auto& v : inside.Vertices())
				{
					v.Normal = -v.Normal;
				}

				for (std::size_t t = 0; t + 2 < inside.Vertices().size(); t += 3)
				{
					std::swap(inside.Vertices()[t + 1], inside.Vertices()[t + 2]);
				}

				e.Append(inside);
				e.Cylinder({ 0, 0.62f, 0 }, Up, 1.14f, 0.02f, 32, EnvBlackPaint, EnvBlackPaint);

				for (int k = 0; k < 22; ++k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / 22.0f;
					const auto at = [&](float angle, float r, float y) { return glm::vec3(std::cos(angle) * r, y, std::sin(angle) * r); };
					e.Quad(at(a, 0.3f, 0.7f), at(a + 0.2f, 0.3f, 0.95f), at(a + 0.34f, 1.1f, 0.92f), at(a + 0.12f, 1.1f, 0.72f), k % 2 ? EnvMetal : EnvMetalDark, &Up);
				}

				e.Lathe({ { 0.36f, 0.74f }, { 0.32f, 1.0f }, { 0.2f, 1.24f }, { 0.02f, 1.36f } }, 20, EnvBlackPaint);
				e.Lathe({ { 0.02f, -2.75f }, { 0.36f, -2.1f }, { 0.52f, -1.7f } }, 24, EnvMetalDark);
				e.Lathe({ { 0.72f, -2.25f }, { 0.84f, -1.9f }, { 0.92f, -1.4f } }, 28, EnvMetal);
				e.Cylinder({ 0, -1.72f, 0 }, Up, 1.0f, 0.02f, 32, EnvBlackPaint, EnvBlackPaint);
				e.Lathe({ { 0.56f, -2.0f }, { 0.68f, -2.02f } }, 28, EnvFlame);
				p.Append(e, place);
				// Its pylon.
				Wing(p, { { { s * 6.7f, -1.35f, -2.6f }, 4.2f, 0.09f }, { { s * 6.7f, -0.7f, -1.0f }, 4.2f, 0.09f } }, { 1, 0, 0 }, EnvAeroWhite, EnvAeroWhite, EnvMetal);
				// Tail.
				Wing(p, { { { s * 0.5f, 1.35f, 16.9f }, 3.9f, 0.1f, -0.04f }, { { s * 7.3f, 2.1f, 20.9f }, 1.5f, 0.09f, -0.04f }, { { s * 7.5f, 2.13f, 21.2f }, 1.1f, 0.07f, -0.04f } }, flat, EnvAeroWhite, EnvAeroGrey, EnvMetal);
				// Main gear: a leg, its brace, a bogie of four, and its door.
				Beam(p, { s * 2.9f, -1.4f, 1.9f }, { s * 2.9f, -3.75f, 1.9f }, 0.2f, EnvAeroWhite, 14);
				Beam(p, { s * 2.9f, -3.2f, 1.9f }, { s * 2.9f, -4.05f, 1.9f }, 0.13f, EnvMetal, 14);
				Beam(p, { s * 2.9f, -3.1f, 1.9f }, { s * 1.6f, -1.6f, 1.9f }, 0.09f, EnvAeroWhite);
				Beam(p, { s * 2.9f, -3.2f, 1.9f }, { s * 2.9f, -1.6f, 0.5f }, 0.08f, EnvAeroWhite);
				Beam(p, { s * 2.9f, -4.05f, 1.1f }, { s * 2.9f, -4.05f, 2.7f }, 0.12f, EnvMetalDark);
				p.Box({ s * 3.35f, -2.35f, 1.9f }, { 0.04f, 0.85f, 0.7f }, About({ 0, 0, 1 }, s * 0.1f), EnvAeroWhite);

				for (const float z : { 1.2f, 2.6f })
				{
					for (const float w : { -0.36f, 0.36f })
					{
						Wheel(p, { s * 2.9f + w, -4.05f, z }, 0.62f, 0.2f);
					}
				}

				// Lights.
				Ball(p, { s * 18.7f, 1.0f, 7.5f }, { 0.14f, 0.1f, 0.22f }, s > 0 ? EnvNeonCyan : EnvBeacon);
				Ball(p, { s * 2.25f, -1.28f, -4.35f }, { 0.36f, 0.22f, 0.22f }, EnvLampHead);
				Ball(p, { s * 0.34f, -2.75f, -11.35f }, { 0.17f, 0.17f, 0.12f }, EnvLampHead);
			}

			// The belly between the wings.
			Sculpted(p, Sculpt::Body({ { -6.4f, 0.5f, -1.6f, -2.3f }, { -4.6f, 1.9f, -0.9f, -2.75f }, { 0.0f, 2.45f, -0.6f, -2.95f }, { 4.0f, 2.2f, -0.8f, -2.85f }, { 6.8f, 0.6f, -1.6f, -2.35f } }, 2.6f), 0.16f,
				[](const glm::vec3&, const glm::vec3&) { return static_cast<int>(EnvAeroGrey); });
			// The fin, all red, with a white eye on it.
			Wing(p, { { { 0, 1.5f, 11.4f }, 9.8f, 0.045f }, { { 0, 2.6f, 14.2f }, 7.0f, 0.08f }, { { 0, 8.9f, 19.6f }, 2.7f, 0.09f }, { { 0, 9.1f, 20.0f }, 2.1f, 0.07f } }, { 1, 0, 0 }, EnvAeroRed, EnvAeroRed, EnvAeroRed);

			for (const float s : { -1.0f, 1.0f })
			{
				const auto disc = [&](float rx, float ry, float off, int swatch)
				{
					const glm::vec3 c(s * off, 5.6f, 19.1f);
					const glm::vec3 out(s, 0, 0);

					for (int k = 0; k < 24; ++k)
					{
						const auto rim = [&](int i)
						{
							const float a = glm::two_pi<float>() * static_cast<float>(i) / 24.0f;
							return c + glm::vec3(0, std::sin(a) * ry * (rx > ry ? 1.0f - 0.35f * std::cos(a) * std::cos(a) : 1.0f), std::cos(a) * rx);
						};
						p.Tri(c, rim(k), rim(k + 1), swatch, &out);
					}
				};
				disc(1.35f, 0.85f, 0.33f, EnvAeroWhite);
				disc(0.52f, 0.52f, 0.345f, EnvAeroRed);
				disc(0.24f, 0.24f, 0.36f, EnvBlackPaint);
			}

			// The nose gear.
			Beam(p, { 0, -1.9f, -11.4f }, { 0, -4.1f, -11.55f }, 0.14f, EnvAeroWhite, 14);
			Beam(p, { 0, -3.0f, -11.45f }, { 0, -2.0f, -12.9f }, 0.07f, EnvAeroWhite);

			for (const float s : { -1.0f, 1.0f })
			{
				Wheel(p, { s * 0.27f, -4.15f, -11.55f }, 0.5f, 0.15f);
				p.Box({ s * 0.55f, -2.75f, -11.5f }, { 0.03f, 0.42f, 1.0f }, About({ 0, 0, 1 }, s * 0.12f), EnvAeroWhite);
			}

			Ball(p, { 0, 2.55f, 1.5f }, { 0.14f, 0.16f, 0.2f }, EnvBeacon);
			Ball(p, { 0, -3.0f, 0.8f }, { 0.14f, 0.16f, 0.2f }, EnvBeacon);
			Beam(p, { 0, 2.4f, -5.5f }, { 0, 2.95f, -5.2f }, 0.05f, EnvAeroWhite);
			return p;
		}();
		return made;
	}

	FlatMesh BiplaneMesh(int paint)
	{
		FlatMesh m;
		const Sculpt::Shape hull = Sculpt::Blend(Sculpt::Body({ { -2.45f, 0.62f, 0.62f, -0.62f }, { -1.6f, 0.7f, 0.72f, -0.7f }, { 0.0f, 0.66f, 0.74f, -0.66f }, { 1.5f, 0.5f, 0.62f, -0.44f }, { 3.4f, 0.26f, 0.4f, -0.1f }, { 5.2f, 0.07f, 0.24f, 0.08f } }, 2.4f),
			Sculpt::Ellipsoid({ 0, 0.62f, 1.05f }, { 0.3f, 0.36f, 0.95f }), 0.2f);
		const Sculpt::Shape seat = Sculpt::Ellipsoid({ 0, 0.86f, 0.35f }, { 0.34f, 0.42f, 0.46f });
		Sculpted(m, Sculpt::Carve(hull, seat, 0.04f), 0.075f,
			[&](const glm::vec3& p, const glm::vec3&)
			{
				if (seat.Distance(p) < 0.04f)
				{
					return static_cast<int>(EnvWoodDark);
				}

				return p.z < -1.9f ? static_cast<int>(EnvMetal) : std::abs(p.y - 0.02f) < 0.09f ? static_cast<int>(EnvAeroWhite) : paint;
			});
		// The pilot, scarf out.
		Ball(m, { 0, 1.02f, 0.4f }, { 0.17f, 0.2f, 0.18f }, EnvWoodDark);
		m.Box({ 0, 1.05f, 0.24f }, { 0.13f, 0.045f, 0.05f }, glm::mat3(1.0f), EnvGlassDark);
		m.Box({ 0.05f, 0.95f, 1.0f }, { 0.03f, 0.09f, 0.5f }, About({ 0, 1, 0 }, 0.15f), EnvRedPaint);
		m.Quad({ -0.24f, 0.8f, -0.12f }, { 0.24f, 0.8f, -0.12f }, { 0.17f, 1.12f, -0.02f }, { -0.17f, 1.12f, -0.02f }, EnvGlassDark);

		// A radial engine behind the propeller.
		for (int k = 0; k < 9; ++k)
		{
			const float a = glm::two_pi<float>() * static_cast<float>(k) / 9.0f;
			const glm::vec3 out(std::cos(a), std::sin(a), 0.0f);

			for (int f = 0; f < 4; ++f)
			{
				m.Cylinder(out * (0.36f + 0.09f * static_cast<float>(f)) + glm::vec3(0, 0, -2.55f), out, f % 2 ? 0.1f : 0.13f, 0.045f, 10, f % 2 ? EnvMetalDark : EnvMetal, EnvMetal);
			}
		}

		Ball(m, { 0, 0, -2.6f }, { 0.3f, 0.3f, 0.24f }, EnvMetalDark);
		FlatMesh nose;
		nose.Lathe({ { 0.2f, 0.0f }, { 0.17f, 0.16f }, { 0.08f, 0.3f }, { 0.01f, 0.35f } }, 16, paint);
		nose.SmoothNormals(60.0f);
		m.Append(nose, glm::translate(glm::mat4(1.0f), { 0, 0, -2.82f }) * glm::rotate(glm::mat4(1.0f), -glm::half_pi<float>(), glm::vec3(1, 0, 0)));

		for (int k = 0; k < 2; ++k)
		{
			const float s = k ? 1.0f : -1.0f;
			const glm::vec3 r = About({ 0, 0, 1 }, 0.5f) * glm::vec3(s, 0, 0);
			const glm::vec3 t = About({ 0, 0, 1 }, 0.5f) * glm::vec3(0, s, 0);
			const glm::vec3 fore(0, 0, -1);

			for (int i = 0; i < 5; ++i)
			{
				const auto at = [&](int n, float side)
				{
					const float u = static_cast<float>(n) / 5.0f;
					const float wide = 0.15f * std::sqrt(std::max(1.0f - std::pow(u * 2.0f - 0.8f, 4.0f), 0.02f));
					return glm::vec3(0, 0, -2.92f) + r * (0.12f + 1.45f * u) + t * side * wide + glm::vec3(0, 0, side * (0.1f - 0.07f * u));
				};
				m.Quad(at(i, -1), at(i + 1, -1), at(i + 1, 1), at(i, 1), i == 4 ? EnvChevronYellow : EnvWood, &fore);
			}
		}

		const glm::vec3 flat(0, 1, 0);

		for (const float s : { -1.0f, 1.0f })
		{
			for (const glm::vec3& w : { glm::vec3(-0.5f, -1.45f, 5.0f), glm::vec3(1.32f, -1.8f, 5.6f) })
			{
				const float y = w.x, z = w.y, span = w.z;
				Wing(m, { { { 0.0f, y, z }, 1.7f, 0.11f }, { { s * 3.4f, y + 0.12f, z }, 1.7f, 0.11f } }, flat, EnvAeroWhite, EnvAeroWhite, paint);
				Wing(m, { { { s * 3.4f, y + 0.12f, z }, 1.7f, 0.11f }, { { s * (span - 0.5f), y + 0.16f, z }, 1.7f, 0.11f }, { { s * (span - 0.15f), y + 0.17f, z + 0.15f }, 1.4f, 0.1f }, { { s * span, y + 0.18f, z + 0.5f }, 0.7f, 0.08f } }, flat, paint, paint, paint);

				// Ribs under the cloth.
				for (int k = 1; k < 10; ++k)
				{
					m.Box({ s * 0.5f * static_cast<float>(k), y + 0.118f + 0.018f * static_cast<float>(k), z + 0.75f }, { 0.012f, 0.012f, 0.62f }, glm::mat3(1.0f), EnvAeroGrey);
				}
			}

			for (const float x : { 1.5f, 3.7f })
			{
				Beam(m, { s * x, -0.4f, -1.1f }, { s * x, 1.4f, -1.4f }, 0.045f, EnvWoodDark);
				Beam(m, { s * x, -0.4f, -0.2f }, { s * x, 1.4f, -0.5f }, 0.045f, EnvWoodDark);
			}

			Beam(m, { s * 1.5f, -0.4f, -1.1f }, { s * 3.7f, 1.4f, -1.4f }, 0.012f, EnvMetal, 5);
			Beam(m, { s * 1.5f, 1.4f, -1.4f }, { s * 3.7f, -0.4f, -1.1f }, 0.012f, EnvMetal, 5);
			Beam(m, { s * 0.35f, 0.6f, -1.2f }, { s * 0.6f, 1.38f, -1.4f }, 0.04f, EnvWoodDark);
			Beam(m, { s * 0.35f, 0.6f, -0.5f }, { s * 0.6f, 1.38f, -0.6f }, 0.04f, EnvWoodDark);
			Beam(m, { s * 0.4f, -0.5f, -1.5f }, { s * 0.95f, -1.35f, -1.35f }, 0.05f, EnvMetalDark);
			Beam(m, { s * 0.4f, -0.5f, -0.7f }, { s * 0.95f, -1.35f, -1.35f }, 0.05f, EnvMetalDark);
			Wheel(m, { s * 1.05f, -1.4f, -1.35f }, 0.38f, 0.09f);
			Wing(m, { { { 0.0f, 0.24f, 4.1f }, 1.25f, 0.07f }, { { s * 1.5f, 0.26f, 4.3f }, 1.0f, 0.07f }, { { s * 1.95f, 0.27f, 4.65f }, 0.5f, 0.06f } }, flat, paint, paint, paint);
		}

		Beam(m, { -0.95f, -1.38f, -1.35f }, { 0.95f, -1.38f, -1.35f }, 0.045f, EnvMetalDark);
		Wing(m, { { { 0, 0.15f, 3.9f }, 1.5f, 0.06f }, { { 0, 1.0f, 4.35f }, 1.15f, 0.07f }, { { 0, 1.35f, 4.75f }, 0.5f, 0.06f } }, { 1, 0, 0 }, EnvAeroWhite, EnvAeroWhite, paint);
		return m;
	}

	FlatMesh TentacleMesh(float length, float thick, float curl)
	{
		FlatMesh m;
		constexpr int Rings = 72;
		constexpr int Around = 26;
		std::vector<glm::vec3> middle(Rings + 1), side(Rings + 1);
		std::vector<float> wide(Rings + 1);
		glm::vec3 p(0.0f);

		for (int k = 0; k <= Rings; ++k)
		{
			const float t = static_cast<float>(k) / Rings;
			const float angle = curl * std::pow(t, 2.2f) - 0.35f * std::sin(t * 3.0f);
			const auto i = static_cast<std::size_t>(k);
			middle[i] = p;
			side[i] = { std::cos(angle), std::sin(angle), 0.0f };
			wide[i] = thick * std::max(std::pow(1.0f - t, 0.8f), 0.04f) * (1.0f + 0.025f * std::sin(static_cast<float>(k) * 1.9f));
			p += glm::vec3(-std::sin(angle), std::cos(angle), 0.0f) * (length / Rings);
		}

		const auto at = [&](int k, int i)
		{
			const float a = glm::two_pi<float>() * static_cast<float>(i) / Around;
			// Flat where the suckers sit.
			const float in = std::cos(a) < -0.6f ? 0.88f : 1.0f;
			const auto n = static_cast<std::size_t>(k);
			return middle[n] + (side[n] * std::cos(a) * in + glm::vec3(0, 0, 1) * std::sin(a)) * wide[n];
		};
		const auto out = [&](int k, int i)
		{
			const float a = glm::two_pi<float>() * static_cast<float>(i) / Around;
			return side[static_cast<std::size_t>(k)] * std::cos(a) + glm::vec3(0, 0, 1) * std::sin(a);
		};

		for (int k = 0; k < Rings; ++k)
		{
			for (int i = 0; i < Around; ++i)
			{
				const bool under = std::cos(glm::two_pi<float>() * (static_cast<float>(i) + 0.5f) / Around) < -0.55f;
				// Round dark patches, their rims cut through the skin.
				const auto patch = [&](int ring, int j)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(j) / Around;
					return under ? -1.0f : std::sin(static_cast<float>(ring) * 0.7f + a * 2.0f) + std::sin(static_cast<float>(ring) * 0.31f - a * 3.0f + 1.7f) - 0.95f;
				};
				const std::array<float, 4> dark{ patch(k, i), patch(k + 1, i), patch(k + 1, i + 1), patch(k, i + 1) };
				CutQuad(m, { at(k, i), at(k + 1, i), at(k + 1, i + 1), at(k, i + 1) }, { out(k, i), out(k + 1, i), out(k + 1, i + 1), out(k, i + 1) }, dark,
					[&](const glm::vec3&, const glm::vec3&, bool above) { return under ? static_cast<int>(EnvFlesh) : above ? static_cast<int>(EnvKrakenDark) : static_cast<int>(EnvKraken); });
			}
		}

		// Suckers: a rim, and the cup sunk into it.
		for (int k = 2; k < Rings - 3; k += k < Rings / 2 ? 2 : 1)
		{
			const auto n = static_cast<std::size_t>(k);
			const float r = wide[n];

			if (r < thick * 0.1f)
			{
				break;
			}

			for (const float z : { -0.38f, 0.38f })
			{
				const glm::vec3 centre = middle[n] - side[n] * r * 0.82f + glm::vec3(0, 0, z * r);
				const float size = std::min(r * 0.25f, length / Rings * (k < Rings / 2 ? 0.95f : 0.48f));
				FlatMesh cup;
				cup.Lathe({ { size, 0.0f }, { size * 0.98f, size * 0.35f }, { size * 0.8f, size * 0.52f }, { size * 0.62f, size * 0.42f }, { size * 0.45f, size * 0.12f }, { 0.01f, size * 0.05f } }, 14, EnvSharkBelly);
				cup.SmoothNormals(70.0f);
				const glm::mat3 r3 = Basis({ 0, 0, 1 }, -side[n]);
				m.Append(cup, glm::translate(glm::mat4(1.0f), centre) * glm::mat4(r3));
			}
		}

		return m;
	}

	FlatMesh CommuterMesh(int paint, bool lit)
	{
		FlatMesh m;
		const Sculpt::Shape body = Sculpt::Body({ { -2.3f, 0.7f, 0.72f, 0.32f }, { -2.05f, 0.86f, 0.82f, 0.22f }, { -1.0f, 0.93f, 0.95f, 0.2f }, { 1.2f, 0.93f, 0.99f, 0.2f }, { 2.1f, 0.87f, 0.98f, 0.24f }, { 2.3f, 0.74f, 0.9f, 0.36f } }, 5.0f);
		const Sculpt::Shape cabin = Sculpt::Body({ { -1.15f, 0.6f, 0.95f, 0.7f }, { -0.45f, 0.72f, 1.38f, 0.7f }, { 0.3f, 0.74f, 1.45f, 0.7f }, { 1.1f, 0.7f, 1.38f, 0.7f }, { 1.85f, 0.58f, 0.98f, 0.7f } }, 3.6f);
		Sculpted(m, Sculpt::Blend(body, cabin, 0.05f), 0.1f, [&](const glm::vec3& p, const glm::vec3& n) { return p.y > 1.02f && n.y < 0.72f && std::abs(p.z - 0.32f) > 0.07f ? static_cast<int>(EnvGlassDark) : p.y < 0.32f ? static_cast<int>(EnvBlackPaint) : paint; });

		for (const float s : { -1.0f, 1.0f })
		{
			for (const float z : { -1.4f, 1.4f })
			{
				Wheel(m, { s * 0.86f, 0.33f, z }, 0.33f, 0.12f);
			}

			Ball(m, { s * 0.6f, 0.62f, -2.24f }, { 0.19f, 0.1f, 0.1f }, lit ? EnvLampHead : EnvWhitePaint, 10);
			m.Box({ s * 0.62f, 0.74f, 2.28f }, { 0.2f, 0.07f, 0.05f }, glm::mat3(1.0f), lit ? EnvBeacon : EnvRedPaint);
		}

		return m;
	}

	FlatMesh LorryMesh(int cab, int box, bool lit)
	{
		FlatMesh m;
		const glm::mat3 one(1.0f);
		Sculpted(m, Sculpt::RoundBox({ 0, 1.75f, -5.6f }, { 1.2f, 1.3f, 1.05f }, one, 0.24f), 0.13f, [&](const glm::vec3& p, const glm::vec3& n) { return p.y > 1.85f && p.y < 2.6f && n.y < 0.5f && p.z < -5.0f ? static_cast<int>(EnvGlassDark) : p.y < 0.75f ? static_cast<int>(EnvMetalDark) : cab; });
		m.Box({ 0, 2.3f, 0.6f }, { 1.25f, 1.5f, 4.9f }, one, box);

		for (int k = 0; k <= 9; ++k)
		{
			const float z = -4.25f + 1.08f * static_cast<float>(k);

			for (const float s : { -1.0f, 1.0f })
			{
				m.Box({ s * 1.26f, 2.3f, z }, { 0.03f, 1.5f, 0.05f }, one, EnvMetal);
			}
		}

		for (const float y : { 0.8f, 3.8f })
		{
			for (const float s : { -1.0f, 1.0f })
			{
				m.Box({ s * 1.27f, y, 0.6f }, { 0.04f, 0.07f, 4.94f }, one, EnvMetal);
			}
		}

		m.Box({ 0, 0.72f, 0.3f }, { 0.5f, 0.14f, 5.4f }, one, EnvMetalDark);

		for (const float s : { -1.0f, 1.0f })
		{
			for (const float z : { -5.5f, -3.4f, 2.6f, 3.7f, 4.8f })
			{
				Wheel(m, { s * 1.0f, 0.5f, z }, 0.5f, 0.17f);
			}

			Ball(m, { s * 0.85f, 1.0f, -6.62f }, { 0.2f, 0.13f, 0.09f }, lit ? EnvLampHead : EnvWhitePaint, 10);
			m.Box({ s * 1.0f, 0.95f, 5.55f }, { 0.18f, 0.08f, 0.05f }, one, lit ? EnvBeacon : EnvRedPaint);
			m.Box({ s * 1.42f, 2.2f, -6.2f }, { 0.12f, 0.22f, 0.06f }, one, EnvBlackPaint);
			Beam(m, { s * 1.15f, 0.8f, -4.4f }, { s * 1.15f, 3.6f, -4.4f }, 0.08f, EnvMetal, 10);
		}

		m.Box({ 0, 0.62f, -6.62f }, { 1.15f, 0.2f, 0.1f }, one, EnvMetal);
		return m;
	}

	FlatMesh TankerMesh(int paint)
	{
		FlatMesh m = LorryMesh(paint, EnvBlackPaint, false);
		// Its box gone, a tank in place of it.
		FlatMesh kept;

		for (std::size_t k = 0; k + 2 < m.Vertices().size(); k += 3)
		{
			const auto* v = &m.Vertices()[k];
			const glm::vec3 c = (v[0].Position + v[1].Position + v[2].Position) / 3.0f;

			if (c.z < -4.3f || c.y < 1.15f)
			{
				const glm::vec3 n = v[0].Normal + v[1].Normal + v[2].Normal;
				kept.Tri(v[0].Position, v[1].Position, v[2].Position, v[0].Swatch, &n);
			}
		}

		kept.SmoothNormals(40.0f);
		FlatMesh tank;
		tank.Lathe({ { 0.02f, -4.95f }, { 0.7f, -4.85f }, { 1.12f, -4.55f }, { 1.25f, -4.1f }, { 1.25f, 4.1f }, { 1.12f, 4.55f }, { 0.7f, 4.85f }, { 0.02f, 4.95f } }, 30, EnvMetal);

		for (const float y : { -2.6f, 0.0f, 2.6f })
		{
			tank.Cylinder({ 0, y, 0 }, Up, 1.28f, 0.12f, 30, paint, paint, true);
		}

		tank.SmoothNormals(45.0f);
		kept.Append(tank, glm::translate(glm::mat4(1.0f), { 0, 2.15f, 0.6f }) * glm::rotate(glm::mat4(1.0f), glm::half_pi<float>(), glm::vec3(1, 0, 0)));

		for (const float z : { -2.0f, 0.6f, 3.2f })
		{
			kept.Cylinder({ 0, 3.45f, z }, Up, 0.32f, 0.1f, 16, EnvMetalDark, EnvMetalDark);
		}

		return kept;
	}

	FlatMesh RailCarMesh(bool front)
	{
		// Eighteen metres.
		FlatMesh m;
		const glm::mat3 one(1.0f);
		const Sculpt::Shape hull = front ? Sculpt::Body({ { -9.0f, 0.95f, 2.0f, 0.7f }, { -8.6f, 1.25f, 2.75f, 0.6f }, { -7.4f, 1.4f, 3.5f, 0.6f }, { -5.5f, 1.42f, 3.65f, 0.6f }, { 8.9f, 1.42f, 3.65f, 0.6f } }, 5.5f)
										 : Sculpt::Body({ { -8.9f, 1.42f, 3.65f, 0.6f }, { 8.9f, 1.42f, 3.65f, 0.6f } }, 5.5f);
		Sculpted(m, hull, 0.2f,
			[&](const glm::vec3& p, const glm::vec3& n)
			{
				if (front && p.z < -7.2f && p.y > 1.9f && n.z < -0.3f)
				{
					return static_cast<int>(EnvGlassDark);
				}

				return p.y < 1.15f ? static_cast<int>(EnvRedPaint) : p.y > 3.25f ? static_cast<int>(EnvMetalDark) : static_cast<int>(EnvAeroWhite);
			});

		for (const float s : { -1.0f, 1.0f })
		{
			for (int k = 0; k < 9; ++k)
			{
				const float z = -6.0f + 1.72f * static_cast<float>(k);

				if (k % 4 == 2)
				{
					m.Box({ s * 1.43f, 1.95f, z }, { 0.02f, 1.1f, 0.62f }, one, EnvContainer1);
				}

				m.Box({ s * 1.445f, 2.35f, z }, { 0.02f, 0.42f, k % 4 == 2 ? 0.4f : 0.72f }, one, EnvWindowWarm);
			}

			if (front)
			{
				Ball(m, { s * 0.75f, 1.25f, -8.85f }, { 0.2f, 0.16f, 0.16f }, EnvLampHead, 12);
			}
		}

		for (const float z : { -6.0f, 6.0f })
		{
			m.Box({ 0, 0.45f, z }, { 1.0f, 0.2f, 1.5f }, one, EnvMetalDark);

			for (const float s : { -1.0f, 1.0f })
			{
				for (const float w : { -0.95f, 0.95f })
				{
					m.Cylinder({ s * 0.72f, 0.42f, z + w }, { 1, 0, 0 }, 0.42f, 0.07f, 20, EnvMetal, EnvMetalDark);
				}
			}
		}

		// What it takes its current with.
		Beam(m, { 0, 3.7f, -1.0f }, { 0, 4.35f, 0.2f }, 0.04f, EnvMetalDark);
		Beam(m, { 0, 4.35f, 0.2f }, { 0, 4.95f, -0.9f }, 0.04f, EnvMetalDark);
		m.Box({ 0, 4.97f, -0.9f }, { 0.7f, 0.03f, 0.12f }, one, EnvMetalDark);
		return m;
	}

	namespace
	{

		// Turned on a lathe along the way it drives (-Z): `profile` is radius and how far forward.
		void Turned(FlatMesh& m, const std::vector<glm::vec2>& profile, int swatch, const glm::vec3& at, int around = 40, float crease = 32.0f)
		{
			FlatMesh part;
			part.Lathe(profile, around, swatch);
			part.SmoothNormals(crease);
			m.Append(part, glm::translate(glm::mat4(1.0f), at) * glm::rotate(glm::mat4(1.0f), -glm::half_pi<float>(), glm::vec3(1, 0, 0)));
		}

		void Upright(FlatMesh& m, const std::vector<glm::vec2>& profile, int swatch, const glm::vec3& at, int around = 32)
		{
			FlatMesh part;
			part.Lathe(profile, around, swatch);
			part.SmoothNormals(32.0f);
			m.Append(part, glm::translate(glm::mat4(1.0f), at));
		}

		// Rim, tyre, hub and spokes, across X.
		void SpokedWheel(FlatMesh& m, const glm::vec3& at, float radius, int paint, int spokes)
		{
			FlatMesh rim;
			rim.Lathe({ { radius * 0.84f, -0.09f }, { radius, -0.09f }, { radius, 0.05f }, { radius * 1.07f, 0.07f }, { radius * 1.07f, 0.11f }, { radius * 0.84f, 0.11f }, { radius * 0.84f, -0.09f } }, 40, EnvMetal);
			rim.Lathe({ { 0.01f, -0.14f }, { radius * 0.2f, -0.13f }, { radius * 0.2f, 0.13f }, { 0.01f, 0.14f } }, 20, paint);
			rim.SmoothNormals(35.0f);
			// The flange goes to the inside of the rail.
			m.Append(rim, glm::translate(glm::mat4(1.0f), at) * glm::rotate(glm::mat4(1.0f), at.x > 0.0f ? glm::half_pi<float>() : -glm::half_pi<float>(), glm::vec3(0, 0, 1)));

			for (int k = 0; k < spokes; ++k)
			{
				const float a = glm::two_pi<float>() * static_cast<float>(k) / static_cast<float>(spokes);
				const glm::vec3 to(0.0f, std::cos(a), std::sin(a));
				Beam(m, at + to * radius * 0.15f, at + to * radius * 0.88f, 0.055f, paint, 8);
			}
		}

	} // namespace

	FlatMesh LocomotiveMesh()
	{
		FlatMesh m;
		const glm::mat3 one(1.0f);
		m.Box({ 0, 1.0f, 0 }, { 1.05f, 0.28f, 8.5f }, one, EnvBlackPaint);
		m.Box({ 0, 1.36f, -0.2f }, { 1.52f, 0.06f, 8.0f }, one, EnvRedPaint); // The running board.
		m.Box({ 0, 1.05f, -8.45f }, { 1.4f, 0.34f, 0.16f }, one, EnvRedPaint);

		// Boiler, smokebox and its door, the bands round it.
		Turned(m, { { 1.32f, -5.4f }, { 1.4f, -5.3f }, { 1.4f, 2.9f }, { 1.36f, 3.0f }, { 1.36f, 5.3f }, { 1.3f, 5.42f }, { 1.14f, 5.46f } }, EnvBlackPaint, { 0, 2.8f, -2.2f }, 56);
		Turned(m, { { 1.14f, 0.0f }, { 1.12f, 0.05f }, { 0.95f, 0.14f }, { 0.6f, 0.24f }, { 0.01f, 0.29f } }, EnvRedPaint, { 0, 2.8f, -7.64f }, 48, 50.0f);
		Turned(m, { { 0.1f, 0.0f }, { 0.1f, 0.42f }, { 0.01f, 0.44f } }, EnvCraneYellow, { 0, 2.8f, -7.64f }, 16);

		for (const float z : { -5.05f, -3.0f, -0.9f, 1.0f })
		{
			Turned(m, { { 1.38f, -0.09f }, { 1.445f, -0.07f }, { 1.445f, 0.07f }, { 1.38f, 0.09f } }, EnvCraneYellow, { 0, 2.8f, z }, 56);
		}

		// Headlamp in a brass ring on its bracket.
		m.Box({ 0, 4.24f, -7.2f }, { 0.22f, 0.12f, 0.24f }, one, EnvBlackPaint);
		Turned(m, { { 0.01f, -0.36f }, { 0.26f, -0.32f }, { 0.4f, -0.12f }, { 0.44f, 0.22f }, { 0.48f, 0.24f }, { 0.48f, 0.32f }, { 0.38f, 0.33f }, { 0.36f, 0.24f } }, EnvCraneYellow, { 0, 4.72f, -7.25f }, 32);
		Turned(m, { { 0.37f, 0.25f }, { 0.25f, 0.31f }, { 0.01f, 0.34f } }, EnvLampHead, { 0, 4.72f, -7.25f }, 32, 60.0f);

		// Chimney, sand dome, steam dome with its whistle and valves.
		Upright(m, { { 0.62f, 0.0f }, { 0.46f, 0.2f }, { 0.4f, 0.4f }, { 0.42f, 0.8f }, { 0.78f, 1.42f }, { 0.84f, 1.5f }, { 0.84f, 1.62f }, { 0.7f, 1.64f }, { 0.52f, 1.2f }, { 0.01f, 1.15f } }, EnvBlackPaint, { 0, 4.0f, -6.0f }, 40);
		Upright(m, { { 0.79f, -0.05f }, { 0.88f, 0.0f }, { 0.88f, 0.08f }, { 0.79f, 0.13f } }, EnvCraneYellow, { 0, 5.47f, -6.0f }, 40);
		Upright(m, { { 0.68f, 0.0f }, { 0.54f, 0.14f }, { 0.52f, 0.5f }, { 0.46f, 0.68f }, { 0.3f, 0.82f }, { 0.01f, 0.88f } }, EnvBlackPaint, { 0, 4.1f, -3.9f });
		Upright(m, { { 0.76f, 0.0f }, { 0.6f, 0.16f }, { 0.58f, 0.7f }, { 0.5f, 0.92f }, { 0.32f, 1.08f }, { 0.01f, 1.15f } }, EnvCraneYellow, { 0, 4.1f, -1.7f });
		Upright(m, { { 0.1f, 0.0f }, { 0.1f, 0.4f }, { 0.13f, 0.42f }, { 0.13f, 0.66f }, { 0.01f, 0.74f } }, EnvCraneYellow, { 0, 4.12f, 0.35f }, 16);

		// The cab: rounded corners, framed windows on every side, a curved roof.
		Sculpted(m, Sculpt::RoundBox({ 0, 3.05f, 4.9f }, { 1.52f, 1.75f, 1.9f }, one, 0.16f), 0.16f, [](const glm::vec3& p, const glm::vec3&) { return p.y < 1.75f ? static_cast<int>(EnvBlackPaint) : static_cast<int>(EnvRedPaint); }, [](const glm::vec3& p) { return p.y - 1.75f; });
		Sculpted(m, Sculpt::Body({ { 2.6f, 1.72f, 5.08f, 4.7f }, { 2.7f, 1.8f, 5.16f, 4.66f }, { 7.2f, 1.8f, 5.16f, 4.66f }, { 7.3f, 1.72f, 5.08f, 4.7f } }, 2.6f), 0.14f, [](const glm::vec3&, const glm::vec3&) { return static_cast<int>(EnvBlackPaint); });

		for (const float x : { -1.0f, 1.0f })
		{
			for (const float z : { 4.15f, 5.65f })
			{
				m.Box({ x * 1.53f, 3.75f, z }, { 0.05f, 0.6f, 0.62f }, one, EnvCraneYellow);
				m.Box({ x * 1.56f, 3.75f, z }, { 0.05f, 0.5f, 0.52f }, one, EnvWindowWarm);
			}

			m.Box({ x * 0.98f, 4.1f, 2.99f }, { 0.36f, 0.36f, 0.05f }, one, EnvCraneYellow);
			m.Box({ x * 0.98f, 4.1f, 2.95f }, { 0.28f, 0.28f, 0.05f }, one, EnvWindowWarm);

			// Handrail along the boiler on its posts.
			Beam(m, { x * 1.55f, 3.35f, -7.3f }, { x * 1.55f, 3.35f, 2.9f }, 0.035f, EnvMetal, 10);

			for (int k = 0; k < 6; ++k)
			{
				const float z = -7.1f + 1.95f * static_cast<float>(k);
				Beam(m, { x * 1.28f, 3.3f, z }, { x * 1.55f, 3.35f, z }, 0.03f, EnvMetal, 8);
			}

			// Cylinder, piston rod, driving wheels and the rods between them.
			Turned(m, { { 0.01f, -0.86f }, { 0.42f, -0.84f }, { 0.48f, -0.78f }, { 0.48f, -0.66f }, { 0.43f, -0.62f }, { 0.43f, 0.62f }, { 0.48f, 0.66f }, { 0.48f, 0.78f }, { 0.42f, 0.84f }, { 0.01f, 0.86f } }, EnvBlackPaint, { x * 1.4f, 0.95f, -6.3f }, 32);

			for (const float z : { -3.4f, -1.1f, 1.2f })
			{
				SpokedWheel(m, { x * 1.2f, 1.0f, z }, 0.98f, EnvRedPaint, 14);
				Turned(m, { { 0.01f, -0.14f }, { 0.14f, -0.14f }, { 0.14f, 0.14f }, { 0.01f, 0.14f } }, EnvMetal, { x * 1.42f, 0.62f, z }, 16);
			}

			for (const float z : { -7.6f, 3.6f, 6.6f })
			{
				SpokedWheel(m, { x * 1.2f, 0.56f, z }, 0.52f, EnvRedPaint, 10);
			}

			m.Box({ x * 1.45f, 0.62f, -1.1f }, { 0.05f, 0.1f, 2.45f }, one, EnvMetal);
			Beam(m, { x * 1.56f, 0.95f, -5.5f }, { x * 1.56f, 0.62f, -1.1f }, 0.075f, EnvMetal, 12);

			// The cowcatcher.
			for (int k = 0; k < 7; ++k)
			{
				const float t = static_cast<float>(k);
				Beam(m, { x * 0.2f * t, 1.15f, -8.6f }, { x * 0.21f * t, 0.22f, -9.95f + 0.2f * t }, 0.055f, EnvMetal, 10);
			}

			Beam(m, { 0, 0.22f, -9.95f }, { x * 1.26f, 0.22f, -8.75f }, 0.07f, EnvMetal, 10);
		}

		return m;
	}

	FlatMesh TankCarMesh()
	{
		FlatMesh m;
		const glm::mat3 one(1.0f);
		m.Box({ 0, 1.12f, 0 }, { 0.55f, 0.22f, 7.2f }, one, EnvMetalDark);
		m.Box({ 0, 1.3f, 0 }, { 1.42f, 0.07f, 7.2f }, one, EnvMetalDark);
		// Domed ends, straps, the filler dome with its walkway.
		Turned(m, { { 0.01f, -6.75f }, { 0.7f, -6.62f }, { 1.2f, -6.3f }, { 1.45f, -5.9f }, { 1.5f, -5.6f }, { 1.5f, 5.6f }, { 1.45f, 5.9f }, { 1.2f, 6.3f }, { 0.7f, 6.62f }, { 0.01f, 6.75f } }, EnvRust, { 0, 2.9f, 0 }, 48, 40.0f);

		for (const float z : { -4.6f, -2.0f, 2.0f, 4.6f })
		{
			Turned(m, { { 1.48f, -0.08f }, { 1.54f, -0.06f }, { 1.54f, 0.06f }, { 1.48f, 0.08f } }, EnvRustDark, { 0, 2.9f, z }, 48);
			m.Box({ 0, 1.6f, z }, { 0.95f, 0.26f, 0.12f }, one, EnvMetalDark);
		}

		Upright(m, { { 0.72f, 0.0f }, { 0.6f, 0.16f }, { 0.6f, 0.42f }, { 0.66f, 0.44f }, { 0.66f, 0.54f }, { 0.4f, 0.66f }, { 0.01f, 0.7f } }, EnvRustDark, { 0, 4.32f, 0 });

		for (const float x : { -1.0f, 1.0f })
		{
			m.Box({ x * 0.95f, 4.36f, 0 }, { 0.22f, 0.03f, 1.9f }, one, EnvMetal);
			Beam(m, { x * 1.56f, 1.3f, 0.9f }, { x * 1.2f, 4.36f, 0.9f }, 0.03f, EnvMetal, 8);
			Beam(m, { x * 1.56f, 1.3f, 1.35f }, { x * 1.2f, 4.36f, 1.35f }, 0.03f, EnvMetal, 8);

			for (int k = 1; k < 9; ++k)
			{
				const float t = static_cast<float>(k) / 9.0f;
				Beam(m, glm::mix(glm::vec3(x * 1.56f, 1.3f, 0.9f), glm::vec3(x * 1.2f, 4.36f, 0.9f), t), glm::mix(glm::vec3(x * 1.56f, 1.3f, 1.35f), glm::vec3(x * 1.2f, 4.36f, 1.35f), t), 0.022f, EnvMetal, 6);
			}

			for (const float z : { -5.2f, 5.2f })
			{
				m.Box({ x * 0.95f, 0.62f, z }, { 0.1f, 0.18f, 1.15f }, one, EnvBlackPaint);

				for (const float w : { -0.85f, 0.85f })
				{
					SpokedWheel(m, { x * 1.12f, 0.48f, z + w }, 0.44f, EnvMetalDark, 8);
				}
			}
		}

		for (const float z : { -7.45f, 7.45f })
		{
			Beam(m, { 0, 1.05f, z - 0.35f }, { 0, 1.05f, z + 0.35f }, 0.12f, EnvMetalDark, 12);
		}

		return m;
	}

	FlatMesh SetPieceModel(const char* name)
	{
		const std::string what = name;
		return what == "shark" ? SharkMesh()
			: what == "airliner" ? AirlinerMesh()
			: what == "biplane"	 ? BiplaneMesh(EnvAeroRed)
			: what == "tentacle" ? TentacleMesh(30.0f, 1.9f, 2.3f)
			: what == "commuter" ? CommuterMesh(EnvAeroRed, true)
			: what == "lorry"	 ? LorryMesh(EnvRedPaint, EnvWhitePaint, true)
			: what == "tanker"	 ? TankerMesh(EnvRedPaint)
			: what == "railcar"	 ? RailCarMesh(true)
			: what == "steam"	 ? LocomotiveMesh()
			: what == "tankcar"	 ? TankCarMesh()
								 : FlatMesh();
	}

} // namespace TakedownRush
