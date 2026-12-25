#include "Tools/Bake/Generators/ZFightCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <tuple>
#include <unordered_map>

namespace TakedownRush
{

	namespace
	{

		struct Face
		{
			glm::vec3 P[3];
			glm::vec3 Normal;
			glm::vec3 Min;
			glm::vec3 Max;
			int Swatch;
			std::size_t First; // Its first vertex.
		};

		// The part of polygon `a` inside triangle `b`, both seen along b's normal.
		std::vector<glm::vec3> Overlap(const Face& a, const Face& b)
		{
			std::vector<glm::vec3> poly(a.P, a.P + 3);

			for (int e = 0; e < 3 && !poly.empty(); ++e)
			{
				const glm::vec3 from = b.P[e];
				const glm::vec3 inward = glm::cross(b.Normal, b.P[(e + 1) % 3] - from);
				std::vector<glm::vec3> kept;

				for (std::size_t i = 0; i < poly.size(); ++i)
				{
					const glm::vec3 p = poly[i];
					const glm::vec3 q = poly[(i + 1) % poly.size()];
					const float dp = glm::dot(p - from, inward);
					const float dq = glm::dot(q - from, inward);

					if (dp >= 0.0f)
					{
						kept.push_back(p);
					}

					if ((dp > 0.0f && dq < 0.0f) || (dp < 0.0f && dq > 0.0f))
					{
						kept.push_back(glm::mix(p, q, dp / (dp - dq)));
					}
				}

				poly = std::move(kept);
			}

			return poly;
		}

		bool Hits(const Face& f, const glm::vec3& from, const glm::vec3& way)
		{
			const glm::vec3 e1 = f.P[1] - f.P[0];
			const glm::vec3 e2 = f.P[2] - f.P[0];
			const glm::vec3 h = glm::cross(way, e2);
			const float det = glm::dot(e1, h);

			if (std::abs(det) < 1e-9f)
			{
				return false;
			}

			const glm::vec3 s = from - f.P[0];
			const float u = glm::dot(s, h) / det;
			const glm::vec3 q = glm::cross(s, e1);
			const float v = glm::dot(way, q) / det;
			return u >= 0.0f && v >= 0.0f && u + v <= 1.0f && glm::dot(e2, q) / det > 0.0f;
		}

	} // namespace

	namespace
	{

		std::vector<Face> FacesOf(const FlatMesh& mesh, float gap)
		{
			std::vector<Face> faces;
			const auto& v = mesh.Vertices();
			faces.reserve(v.size() / 3);

			for (std::size_t i = 0; i + 2 < v.size(); i += 3)
			{
				Face f{ { v[i].Position, v[i + 1].Position, v[i + 2].Position }, {}, {}, {}, v[i].Swatch, i };
				const glm::vec3 n = glm::cross(f.P[1] - f.P[0], f.P[2] - f.P[0]);
				const float area = glm::length(n);

				if (area < 1e-8f)
				{
					continue;
				}

				f.Normal = n / area;
				f.Min = glm::min(glm::min(f.P[0], f.P[1]), f.P[2]) - gap;
				f.Max = glm::max(glm::max(f.P[0], f.P[1]), f.P[2]) + gap;
				faces.push_back(f);
			}

			return faces;
		}

		// Calls `meet(a, b, at, distance, area)` for each piece of a that lies within `gap` of b, a face of
		// another colour looking the same way (b the one added first).
		template <typename Meet>
		void EachFight(const std::vector<Face>& faces, float gap, const Meet& meet)
		{
			constexpr float Cell = 0.25f;
			const auto cellOf = [](const glm::vec3& p) { return glm::ivec3(glm::floor(p / Cell)); };
			const auto key = [](const glm::ivec3& c)
			{ return (static_cast<std::uint64_t>(c.x + 0x80000) << 40) ^ (static_cast<std::uint64_t>(c.y + 0x80000) << 20) ^ static_cast<std::uint64_t>(c.z + 0x80000); };
			std::unordered_map<std::uint64_t, std::vector<int>> grid;

			for (int i = 0; i < static_cast<int>(faces.size()); ++i)
			{
				const glm::ivec3 a = cellOf(faces[static_cast<std::size_t>(i)].Min);
				const glm::ivec3 b = cellOf(faces[static_cast<std::size_t>(i)].Max);

				for (int x = a.x; x <= b.x; ++x)
				{
					for (int y = a.y; y <= b.y; ++y)
					{
						for (int z = a.z; z <= b.z; ++z)
						{
							grid[key({ x, y, z })].push_back(i);
						}
					}
				}
			}

			for (const auto& [cell, list] : grid)
			{
				for (std::size_t x = 1; x < list.size(); ++x)
				{
					const Face& a = faces[static_cast<std::size_t>(list[x])];

					for (std::size_t y = 0; y < x; ++y)
					{
						const Face& b = faces[static_cast<std::size_t>(list[y])];

						if (a.Swatch == b.Swatch || glm::dot(a.Normal, b.Normal) < 0.985f || glm::any(glm::greaterThan(a.Min, b.Max)) || glm::any(glm::greaterThan(b.Min, a.Max)) ||
							key(cellOf(glm::max(a.Min, b.Min))) != cell) // Each pair once, in the first cell they share.
						{
							continue;
						}

						const std::vector<glm::vec3> shared = Overlap(a, b);

						for (std::size_t k = 1; k + 1 < shared.size(); ++k)
						{
							// In quarters, so that a face passing through another at a slight angle counts only where they are close.
							const glm::vec3 p[3] = { shared[0], shared[k], shared[k + 1] };
							const float area = glm::length(glm::cross(p[1] - p[0], p[2] - p[0])) * 0.5f;
							const glm::vec3 mid = (p[0] + p[1] + p[2]) / 3.0f;

							for (int part = 0; part < 4 && area > 1e-7f; ++part)
							{
								const glm::vec3 at = part == 3 ? mid : glm::mix(mid, p[part], 0.6f);
								const float d = std::abs(glm::dot(at - b.P[0], b.Normal));

								if (d < gap)
								{
									meet(a, b, at, d, area * 0.25f);
								}
							}
						}
					}
				}
			}
		}

	} // namespace

	std::vector<ZFight> FindZFights(const FlatMesh& mesh, float gap, float leastArea)
	{
		const std::vector<Face> faces = FacesOf(mesh, gap);
		std::map<std::tuple<int, int, int, int, int>, ZFight> found;

		const auto seen = [&](const glm::vec3& p, const glm::vec3& n)
		{
			const glm::mat3 basis = Basis(std::abs(n.y) < 0.9f ? glm::cross(n, glm::vec3(0, 1, 0)) : glm::vec3(1, 0, 0), n);

			for (const glm::vec2 lean : { glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(-1, 0), glm::vec2(0, 1), glm::vec2(0, -1) })
			{
				const glm::vec3 way = glm::normalize(n + (basis[0] * lean.x + basis[2] * lean.y) * 1.2f);

				if (way.y < -0.35f && p.y < 0.0f)
				{
					continue; // Only the road sees it.
				}

				if (std::none_of(faces.begin(), faces.end(), [&](const Face& f) { return Hits(f, p + n * 0.0045f, way); }))
				{
					return true;
				}
			}

			return false;
		};

		EachFight(faces, gap,
			[&](const Face& a, const Face& b, const glm::vec3& at, float d, float area)
			{
				const glm::ivec3 region(glm::floor(at / 0.6f));
				const std::tuple place{ std::min(a.Swatch, b.Swatch), std::max(a.Swatch, b.Swatch), region.x, region.y, region.z };

				if (!seen(at, b.Normal))
				{
					return;
				}

				ZFight& spot = found.try_emplace(place, ZFight{ a.Swatch, b.Swatch, 0.0f, d, at }).first->second;
				spot.Area += area;
				spot.Gap = std::min(spot.Gap, d);
			});

		std::vector<ZFight> fights;

		for (const auto& [where, fight] : found)
		{
			if (fight.Area >= leastArea)
			{
				fights.push_back(fight);
			}
		}

		std::sort(fights.begin(), fights.end(), [](const ZFight& a, const ZFight& b) { return a.Area > b.Area; });
		return fights;
	}

	namespace
	{

		// Bodywork, then what is let into it, then what is stuck on it.
		int Rank(int swatch)
		{
			static constexpr int Low[] = { SwInterior, SwPaint, SwPaintDark, SwTrailer, SwMetalDark, SwTrim, SwGlass, SwChrome, SwGrille, SwRim };

			for (int i = 0; i < static_cast<int>(std::size(Low)); ++i)
			{
				if (Low[i] == swatch)
				{
					return i;
				}
			}

			return 100 + swatch;
		}

	} // namespace

	void SeparateLayers(FlatMesh& mesh, float gap)
	{
		using Corner = std::tuple<int, int, int, int>;
		const auto cornerOf = [](const glm::vec3& p, int swatch) { const glm::ivec3 q(glm::round(p * 5000.0f)); return Corner{ q.x, q.y, q.z, swatch }; };

		for (int pass = 0; pass < 40; ++pass)
		{
			const std::vector<Face> faces = FacesOf(mesh, gap);
			std::map<Corner, glm::vec3> moves;
			auto& v = mesh.Vertices();

			EachFight(faces, gap,
				[&](const Face& a, const Face& b, const glm::vec3&, float, float)
				{
					// Dark linings go in behind what they line; of any other two the one higher in the order
					// goes on top. One order for all, or three layers would push each other about for ever.
					const bool lining = a.Swatch == SwInterior || b.Swatch == SwInterior;
					const Face& mover = lining ? (a.Swatch == SwInterior ? a : b) : (Rank(a.Swatch) > Rank(b.Swatch) ? a : b);

					for (std::size_t k = 0; k < 3; ++k)
					{
						moves[cornerOf(v[mover.First + k].Position, mover.Swatch)] += mover.Normal * (lining ? -1.0f : 1.0f);
					}
				});

			if (moves.empty())
			{
				return;
			}

			for (auto& vertex : v)
			{
				if (const auto it = moves.find(cornerOf(vertex.Position, vertex.Swatch)); it != moves.end() && glm::length(it->second) > 1e-4f)
				{
					vertex.Position += glm::normalize(it->second) * (gap * (pass % 8 == 7 ? 3.1f : 1.25f)); // Now and then a stride, past what stands in the way.
				}
			}
		}
	}

} // namespace TakedownRush
