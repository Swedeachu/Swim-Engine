#include "Tools/Bake/CastField.h"
#include "Tools/Bake/CastSculpt.h"

#include "Engine/Systems/Renderer/Runtime/SculptMesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <utility>

// From solids to a skinned mesh laid out for a texture of its own: skinned finely and evenly, thinned
// where that is not seen, weighed to the bones, and cut into flat-ish pieces packed into a square.
namespace SuperStrikers::Art
{

	namespace
	{

		constexpr int CellTexels = 2; // The packing works in squares of this many.

		using Influence = Swim::Render::SkinInfluence;

		// All groups in one list of triangles.
		struct Raw
		{
			std::vector<glm::vec3> Points;
			std::vector<glm::vec3> Normals;
			std::vector<Influence> Weights;
			std::vector<std::uint8_t> Group; // Of each point.
			std::vector<std::uint32_t> Faces; // Three each.
		};

		std::uint64_t Edge(std::uint32_t a, std::uint32_t b) { return (static_cast<std::uint64_t>(std::min(a, b)) << 32u) | std::max(a, b); }

		glm::vec3 SlopeAt(const Field& field, const glm::vec3& p, float e, const glm::vec3& otherwise)
		{
			const auto near = field.Near(p);
			const glm::vec3 n(field.Distance(p + glm::vec3(e, 0, 0), near) - field.Distance(p - glm::vec3(e, 0, 0), near), field.Distance(p + glm::vec3(0, e, 0), near) - field.Distance(p - glm::vec3(0, e, 0), near),
				field.Distance(p + glm::vec3(0, 0, e), near) - field.Distance(p - glm::vec3(0, 0, e), near));
			const float l = glm::length(n);
			return l > 1.0e-7f ? n / l : otherwise;
		}

		// Which bones the skin at `p` goes with: those of the solids near it, by how near.
		Influence Weigh(const Field& field, const glm::vec3& p, float bleed)
		{
			std::array<float, MostJoints> share{};
			float least = 1.0e9f;
			std::array<std::pair<float, std::uint16_t>, 64> close{};
			std::size_t count = 0;

			for (const std::uint16_t i : field.Near(p))
			{
				const Solid& solid = field.Of.Solids[i];

				if (solid.How != Solid::Op::Add || solid.Hug <= 0.0f || count == close.size())
				{
					continue;
				}

				const float d = SolidDistance(solid, p);
				close[count++] = { d, i };
				least = std::min(least, d);
			}

			for (std::size_t k = 0; k < count; ++k)
			{
				const float over = (close[k].first - least) / bleed;

				if (over < 6.0f)
				{
					const Solid& solid = field.Of.Solids[close[k].second];
					const Bond bond = SolidBond(solid, p);
					const float w = std::exp(-over) * solid.Hug;
					share[static_cast<std::size_t>(bond.First)] += w * (1.0f - bond.Share);
					share[static_cast<std::size_t>(bond.Second)] += w * bond.Share;
				}
			}

			Influence out;
			float total = 0.0f;

			for (std::size_t k = 0; k < 4; ++k)
			{
				const auto most = std::max_element(share.begin(), share.end());
				out.Joints[k] = *most > 1.0e-4f ? static_cast<std::uint16_t>(most - share.begin()) : std::uint16_t{ 0 };
				out.Weights[k] = *most > 1.0e-4f ? *most : 0.0f;
				total += out.Weights[k];
				*most = 0.0f;
			}

			if (total <= 0.0f)
			{
				out.Weights = { 1.0f, 0.0f, 0.0f, 0.0f };
				total = 1.0f;
			}

			for (float& w : out.Weights)
			{
				w /= total;
			}

			return out;
		}

		// How differently two corners move, 0..2.
		float Apart(const Influence& a, const Influence& b)
		{
			float sum = 0.0f;

			for (std::size_t i = 0; i < 4; ++i)
			{
				float there = 0.0f;
				float back = 0.0f;

				for (std::size_t k = 0; k < 4; ++k)
				{
					there += b.Joints[k] == a.Joints[i] ? b.Weights[k] : 0.0f;
					back += a.Joints[k] == b.Joints[i] ? a.Weights[k] : 0.0f;
				}

				sum += std::abs(a.Weights[i] - there) + (back <= 0.0f ? b.Weights[i] : 0.0f);
			}

			return sum;
		}

		// --- Thinning -----------------------------------------------------------------------------

		// The sum of squared distances to a set of planes.
		struct Quadric
		{
			double A[10]{};

			void Plane(const glm::dvec3& n, double d, double w)
			{
				A[0] += w * n.x * n.x;
				A[1] += w * n.x * n.y;
				A[2] += w * n.x * n.z;
				A[3] += w * n.x * d;
				A[4] += w * n.y * n.y;
				A[5] += w * n.y * n.z;
				A[6] += w * n.y * d;
				A[7] += w * n.z * n.z;
				A[8] += w * n.z * d;
				A[9] += w * d * d;
			}

			void Add(const Quadric& o)
			{
				for (int i = 0; i < 10; ++i)
				{
					A[i] += o.A[i];
				}
			}

			double At(const glm::vec3& p) const
			{
				const double x = p.x, y = p.y, z = p.z;
				return A[0] * x * x + 2 * A[1] * x * y + 2 * A[2] * x * z + 2 * A[3] * x + A[4] * y * y + 2 * A[5] * y * z + 2 * A[6] * y + A[7] * z * z + 2 * A[8] * z + A[9];
			}
		};

		// Collapses the edges missed least until `most` faces are left. `worth` of each group: how close
		// it is looked at.
		void Thin(Raw& raw, int most, const std::vector<float>& worth)
		{
			const std::size_t points = raw.Points.size();
			std::vector<Quadric> quadrics(points);
			std::vector<std::vector<std::uint32_t>> around(points);
			std::vector<std::uint32_t> version(points, 0);
			std::vector<bool> gone(points, false);
			std::vector<bool> dead(raw.Faces.size() / 3, false);
			int left = static_cast<int>(dead.size());

			for (std::uint32_t f = 0; f < dead.size(); ++f)
			{
				const std::array<std::uint32_t, 3> v{ raw.Faces[f * 3], raw.Faces[f * 3 + 1], raw.Faces[f * 3 + 2] };
				glm::dvec3 n = glm::cross(glm::dvec3(raw.Points[v[1]] - raw.Points[v[0]]), glm::dvec3(raw.Points[v[2]] - raw.Points[v[0]]));
				const double area = glm::length(n);

				for (const std::uint32_t i : v)
				{
					around[i].push_back(f);

					if (area > 1.0e-14)
					{
						const glm::dvec3 unit = n / area;
						quadrics[i].Plane(unit, -glm::dot(unit, glm::dvec3(raw.Points[v[0]])), area * worth[raw.Group[i]]);
					}
				}
			}

			struct Fold
			{
				double Cost;
				std::uint32_t A, B;
				std::uint32_t Va, Vb;
				float T;

				bool operator<(const Fold& o) const { return Cost > o.Cost; }
			};

			std::priority_queue<Fold> heap;
			const auto offer = [&](std::uint32_t a, std::uint32_t b)
			{
				Quadric q = quadrics[a];
				q.Add(quadrics[b]);
				const glm::vec3 d = raw.Points[b] - raw.Points[a];
				const double length2 = glm::dot(d, d);
				const double both = (3.0e-6 * Apart(raw.Weights[a], raw.Weights[b]) + 1.5e-7) * length2 * worth[raw.Group[a]];
				Fold best{ 1.0e30, a, b, version[a], version[b], 0.5f };

				for (const float t : { 0.5f, 0.0f, 1.0f, 0.25f, 0.75f })
				{
					if (const double cost = std::max(q.At(raw.Points[a] + d * t), 0.0) + both; cost < best.Cost * 0.98)
					{
						best.Cost = cost;
						best.T = t;
					}
				}

				heap.push(best);
			};

			for (std::uint32_t f = 0; f < dead.size(); ++f)
			{
				for (std::size_t k = 0; k < 3; ++k)
				{
					const std::uint32_t a = raw.Faces[f * 3 + k];
					const std::uint32_t b = raw.Faces[f * 3 + (k + 1) % 3];

					if (a < b)
					{
						offer(a, b);
					}
				}
			}

			std::vector<std::uint32_t> ring;
			std::vector<std::uint32_t> other;
			const auto neighbours = [&](std::uint32_t v, std::vector<std::uint32_t>& out)
			{
				out.clear();

				for (const std::uint32_t f : around[v])
				{
					for (std::size_t k = 0; k < 3; ++k)
					{
						if (const std::uint32_t i = raw.Faces[f * 3 + k]; i != v)
						{
							out.push_back(i);
						}
					}
				}

				std::sort(out.begin(), out.end());
				out.erase(std::unique(out.begin(), out.end()), out.end());
			};

			while (left > most && !heap.empty())
			{
				const Fold fold = heap.top();
				heap.pop();

				if (gone[fold.A] || gone[fold.B] || version[fold.A] != fold.Va || version[fold.B] != fold.Vb)
				{
					continue;
				}

				// Two and only two faces may share it, or the surface would fold onto itself.
				neighbours(fold.A, ring);
				neighbours(fold.B, other);
				std::size_t shared = 0;

				for (const std::uint32_t i : ring)
				{
					shared += std::binary_search(other.begin(), other.end(), i) ? 1u : 0u;
				}

				if (shared != 2 || ring.size() + other.size() > 24)
				{
					continue;
				}

				const glm::vec3 to = glm::mix(raw.Points[fold.A], raw.Points[fold.B], fold.T);
				bool flips = false;

				for (const std::uint32_t v : { fold.A, fold.B })
				{
					for (const std::uint32_t f : around[v])
					{
						const std::array<std::uint32_t, 3> i{ raw.Faces[f * 3], raw.Faces[f * 3 + 1], raw.Faces[f * 3 + 2] };
						const bool hasA = i[0] == fold.A || i[1] == fold.A || i[2] == fold.A;
						const bool hasB = i[0] == fold.B || i[1] == fold.B || i[2] == fold.B;

						if (hasA && hasB)
						{
							continue;
						}

						std::array<glm::vec3, 3> p{ raw.Points[i[0]], raw.Points[i[1]], raw.Points[i[2]] };
						const glm::vec3 before = glm::cross(p[1] - p[0], p[2] - p[0]);

						for (std::size_t k = 0; k < 3; ++k)
						{
							p[k] = i[k] == v ? to : p[k];
						}

						const glm::vec3 after = glm::cross(p[1] - p[0], p[2] - p[0]);
						const float size = glm::length(after);
						const float longest = std::max({ glm::length(p[1] - p[0]), glm::length(p[2] - p[1]), glm::length(p[0] - p[2]) });
						flips = flips || size < longest * longest * 0.06f || glm::dot(before, after) < 0.35f * glm::length(before) * size;
					}
				}

				if (flips)
				{
					continue;
				}

				raw.Points[fold.A] = to;
				quadrics[fold.A].Add(quadrics[fold.B]);
				raw.Weights[fold.A] = fold.T > 0.5f ? raw.Weights[fold.B] : raw.Weights[fold.A];
				raw.Normals[fold.A] = glm::normalize(glm::mix(raw.Normals[fold.A], raw.Normals[fold.B], fold.T) + glm::vec3(0.0f, 1.0e-6f, 0.0f));
				gone[fold.B] = true;

				for (const std::uint32_t f : around[fold.B])
				{
					const bool hasA = raw.Faces[f * 3] == fold.A || raw.Faces[f * 3 + 1] == fold.A || raw.Faces[f * 3 + 2] == fold.A;

					if (hasA)
					{
						dead[f] = true;
						--left;
						continue;
					}

					for (std::size_t k = 0; k < 3; ++k)
					{
						raw.Faces[f * 3 + k] = raw.Faces[f * 3 + k] == fold.B ? fold.A : raw.Faces[f * 3 + k];
					}

					around[fold.A].push_back(f);
				}

				around[fold.B].clear();

				for (const std::uint32_t i : ring)
				{
					std::erase_if(around[i], [&](std::uint32_t f) { return dead[f]; });
				}

				std::erase_if(around[fold.A], [&](std::uint32_t f) { return dead[f]; });
				++version[fold.A];
				neighbours(fold.A, ring);

				for (const std::uint32_t i : ring)
				{
					offer(std::min(fold.A, i), std::max(fold.A, i));
				}
			}

			std::vector<std::uint32_t> kept;

			for (std::uint32_t f = 0; f < dead.size(); ++f)
			{
				if (!dead[f])
				{
					kept.insert(kept.end(), { raw.Faces[f * 3], raw.Faces[f * 3 + 1], raw.Faces[f * 3 + 2] });
				}
			}

			raw.Faces = std::move(kept);
		}

		// Shirts under jackets, arms under sleeves: what lies on or just over something worn goes under it.
		void Tuck(Raw& raw, const std::vector<Field>& fields, const std::vector<bool>& used)
		{
			constexpr float Deepest = 0.065f;
			constexpr float Step = 0.005f;
			constexpr float Under = 0.009f;

			for (std::size_t i = 0; i < raw.Points.size(); ++i)
			{
				for (std::size_t g = raw.Group[i] + std::size_t{ 1 }; used[i] && g < fields.size(); ++g)
				{
					if (!fields[g].Of.Over || fields[g].Outside(raw.Points[i]) > Deepest)
					{
						continue;
					}

					for (float in = 0.0f; in <= Deepest; in += Step)
					{
						const glm::vec3 p = raw.Points[i] - raw.Normals[i] * in;

						if (const float d = fields[g].Distance(p); d < 0.0f)
						{
							raw.Points[i] = d > -Under ? p - raw.Normals[i] * (Under + d) : p;
							break;
						}
					}
				}
			}
		}

		// --- Laying out ---------------------------------------------------------------------------

		// One piece of the surface, all of it facing about the same way.
		struct Chart
		{
			std::vector<std::uint32_t> Faces;
			int Axis = 0; // 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z.
			float Texels = 1.0f;
			glm::vec2 Low{ 1.0e9f };
			glm::vec2 High{ -1.0e9f };
			glm::ivec2 At{ 0 }; // Cells.
			bool Turned = false;
		};

		glm::vec3 AxisOf(int axis)
		{
			glm::vec3 v(0.0f);
			v[axis / 2] = axis % 2 == 0 ? 1.0f : -1.0f;
			return v;
		}

		glm::vec2 Lay(const glm::vec3& p, int axis)
		{
			switch (axis / 2)
			{
			case 0:
				return { p.z, -p.y };
			case 1:
				return { p.x, p.z };
			default:
				return { p.x, -p.y };
			}
		}

		// Puts the pieces into a square of `cells` at `scale` cells a metre; false if they do not fit.
		bool Pack(std::vector<Chart>& charts, const Raw& raw, float scale, int cells)
		{
			std::vector<int> sky(static_cast<std::size_t>(cells), 0);
			std::vector<int> bottom;
			std::vector<int> top;

			for (Chart& chart : charts)
			{
				const float s = scale * chart.Texels;
				glm::vec2 size = (chart.High - chart.Low) * s;
				chart.Turned = size.y > size.x;

				if (chart.Turned)
				{
					std::swap(size.x, size.y);
				}

				const int wide = static_cast<int>(size.x) + 4;
				const int tall = static_cast<int>(size.y) + 4;

				if (wide > cells)
				{
					return false;
				}

				bottom.assign(static_cast<std::size_t>(wide), tall);
				top.assign(static_cast<std::size_t>(wide), 0);

				for (const std::uint32_t f : chart.Faces)
				{
					glm::vec2 low(1.0e9f);
					glm::vec2 high(-1.0e9f);

					for (std::uint32_t k = 0; k < 3; ++k)
					{
						glm::vec2 at = (Lay(raw.Points[raw.Faces[f * 3 + k]], chart.Axis) - chart.Low) * s;
						at = chart.Turned ? glm::vec2(at.y, at.x) : at;
						low = glm::min(low, at);
						high = glm::max(high, at);
					}

					const int x0 = std::max(static_cast<int>(low.x), 0);
					const int x1 = std::min(static_cast<int>(high.x) + 3, wide - 1);

					for (int x = x0; x <= x1; ++x)
					{
						bottom[static_cast<std::size_t>(x)] = std::min(bottom[static_cast<std::size_t>(x)], std::max(static_cast<int>(low.y), 0));
						top[static_cast<std::size_t>(x)] = std::max(top[static_cast<std::size_t>(x)], std::min(static_cast<int>(high.y) + 4, tall));
					}
				}

				int best = cells;
				int where = -1;

				for (int x = 0; x + wide <= cells; ++x)
				{
					int y = 0;

					for (int i = 0; i < wide && y < best; ++i)
					{
						y = std::max(y, sky[static_cast<std::size_t>(x + i)] - bottom[static_cast<std::size_t>(i)]);
					}

					if (y < best)
					{
						best = y;
						where = x;
					}
				}

				if (where < 0 || best + tall > cells)
				{
					return false;
				}

				chart.At = { where, best };

				for (int i = 0; i < wide; ++i)
				{
					sky[static_cast<std::size_t>(where + i)] = std::max(sky[static_cast<std::size_t>(where + i)], best + top[static_cast<std::size_t>(i)]);
				}
			}

			return true;
		}

		// Cuts the surface into pieces, the largest first.
		std::vector<Chart> CutUp(const Raw& raw, const Sculpture& sculpture)
		{
			const std::size_t count = raw.Faces.size() / 3;
			std::vector<glm::vec3> looks(count);
			std::vector<std::uint8_t> way(count);
			std::unordered_map<std::uint64_t, std::array<std::int32_t, 2>> edges;
			edges.reserve(count * 2);

			for (std::size_t f = 0; f < count; ++f)
			{
				glm::vec3 n(0.0f);

				for (std::size_t k = 0; k < 3; ++k)
				{
					n += raw.Normals[raw.Faces[f * 3 + k]] * 0.4f;
					auto& both = edges.try_emplace(Edge(raw.Faces[f * 3 + k], raw.Faces[f * 3 + (k + 1) % 3]), std::array<std::int32_t, 2>{ -1, -1 }).first->second;
					(both[0] < 0 ? both[0] : both[1]) = static_cast<std::int32_t>(f);
				}

				// The face itself has the last word: laid out along another axis it could turn over.
				const glm::vec3 a = raw.Points[raw.Faces[f * 3]];
				const glm::vec3 flat = glm::cross(raw.Points[raw.Faces[f * 3 + 1]] - a, raw.Points[raw.Faces[f * 3 + 2]] - a);
				n += glm::length(flat) > 1.0e-10f ? glm::normalize(flat) * 1.5f : glm::vec3(0.0f);
				looks[f] = glm::length(n) > 1.0e-5f ? glm::normalize(n) : glm::vec3(0, 1, 0);
				int best = 0;

				for (int axis = 1; axis < 6; ++axis)
				{
					best = glm::dot(looks[f], AxisOf(axis)) > glm::dot(looks[f], AxisOf(best)) ? axis : best;
				}

				way[f] = static_cast<std::uint8_t>(best);
			}

			const auto beside = [&](std::size_t f, std::size_t k) -> std::int32_t
			{
				const auto& both = edges[Edge(raw.Faces[f * 3 + k], raw.Faces[f * 3 + (k + 1) % 3])];
				return both[0] == static_cast<std::int32_t>(f) ? both[1] : both[0];
			};

			// The odd ones out go with their neighbours.
			for (int round = 0; round < 6; ++round)
			{
				for (std::size_t f = 0; f < count; ++f)
				{
					std::array<int, 6> votes{};

					for (std::size_t k = 0; k < 3; ++k)
					{
						if (const std::int32_t other = beside(f, k); other >= 0)
						{
							++votes[way[static_cast<std::size_t>(other)]];
						}
					}

					const int most = static_cast<int>(std::max_element(votes.begin(), votes.end()) - votes.begin());

					if (most != way[f] && votes[static_cast<std::size_t>(most)] >= 2 && glm::dot(looks[f], AxisOf(most)) > 0.4f)
					{
						way[f] = static_cast<std::uint8_t>(most);
					}
				}
			}

			std::vector<Chart> charts;
			const auto gather = [&]()
			{
				std::vector<bool> taken(count, false);
				charts.clear();

				for (std::size_t f = 0; f < count; ++f)
				{
					if (taken[f])
					{
						continue;
					}

					Chart chart;
					chart.Axis = way[f];
					chart.Texels = sculpture.Groups[raw.Group[raw.Faces[f * 3]]].Texels;
					chart.Faces.push_back(static_cast<std::uint32_t>(f));
					taken[f] = true;

					for (std::size_t at = 0; at < chart.Faces.size(); ++at)
					{
						for (std::size_t k = 0; k < 3; ++k)
						{
							const std::int32_t other = beside(chart.Faces[at], k);

							if (other >= 0 && !taken[static_cast<std::size_t>(other)] && way[static_cast<std::size_t>(other)] == way[f])
							{
								taken[static_cast<std::size_t>(other)] = true;
								chart.Faces.push_back(static_cast<std::uint32_t>(other));
							}
						}
					}

					charts.push_back(std::move(chart));
				}
			};
			gather();

			// Crumbs join the piece beside them if they face at all that way.
			for (const Chart& chart : charts)
			{
				if (chart.Faces.size() > 8)
				{
					continue;
				}

				std::array<int, 6> votes{};

				for (const std::uint32_t f : chart.Faces)
				{
					for (std::size_t k = 0; k < 3; ++k)
					{
						if (const std::int32_t other = beside(f, k); other >= 0 && way[static_cast<std::size_t>(other)] != chart.Axis)
						{
							++votes[way[static_cast<std::size_t>(other)]];
						}
					}
				}

				const int most = static_cast<int>(std::max_element(votes.begin(), votes.end()) - votes.begin());

				if (votes[static_cast<std::size_t>(most)] > 0 && std::all_of(chart.Faces.begin(), chart.Faces.end(), [&](std::uint32_t f) { return glm::dot(looks[f], AxisOf(most)) > 0.25f; }))
				{
					for (const std::uint32_t f : chart.Faces)
					{
						way[f] = static_cast<std::uint8_t>(most);
					}
				}
			}

			gather();

			for (Chart& chart : charts)
			{
				for (const std::uint32_t f : chart.Faces)
				{
					for (std::size_t k = 0; k < 3; ++k)
					{
						const glm::vec2 at = Lay(raw.Points[raw.Faces[f * 3 + k]], chart.Axis);
						chart.Low = glm::min(chart.Low, at);
						chart.High = glm::max(chart.High, at);
					}
				}
			}

			const auto across = [](const Chart& c)
			{
				const glm::vec2 size = (c.High - c.Low) * c.Texels;
				return std::min(size.x, size.y) + 0.2f * std::max(size.x, size.y);
			};
			std::stable_sort(charts.begin(), charts.end(), [&](const Chart& a, const Chart& b) { return across(a) > across(b); });
			return charts;
		}

	} // namespace

	Skinned MakeSkin(const Sculpture& sculpture, int texels, int triangles)
	{
		Raw raw;
		std::vector<Field> fields;
		std::vector<float> worth;
		fields.reserve(sculpture.Groups.size());

		for (const Group& group : sculpture.Groups)
		{
			fields.emplace_back(group, std::max(group.Cell * 11.0f, 0.12f));
			worth.push_back(group.Texels * group.Texels);
		}

		for (std::size_t g = 0; g < fields.size(); ++g)
		{
			const Field& field = fields[g];
			const Engine::Sculpt::Skin skin = Engine::Sculpt::MakeSkin({ [&field](const glm::vec3& p) { return field.Distance(p); }, field.low, field.high }, field.Of.Cell);
			const auto base = static_cast<std::uint32_t>(raw.Points.size());
			raw.Points.insert(raw.Points.end(), skin.Positions.begin(), skin.Positions.end());
			raw.Normals.insert(raw.Normals.end(), skin.Normals.begin(), skin.Normals.end());
			raw.Group.resize(raw.Points.size(), static_cast<std::uint8_t>(g));

			for (const glm::vec3& p : skin.Positions)
			{
				raw.Weights.push_back(Weigh(field, p, field.Of.Bleed));
			}

			for (std::size_t q = 0; q + 3 < skin.Quads.size(); q += 4)
			{
				const std::array<std::uint32_t, 4> i{ base + skin.Quads[q], base + skin.Quads[q + 1], base + skin.Quads[q + 2], base + skin.Quads[q + 3] };
				const glm::vec3 a = raw.Points[i[0]] - raw.Points[i[2]];
				const glm::vec3 b = raw.Points[i[1]] - raw.Points[i[3]];

				if (glm::dot(a, a) <= glm::dot(b, b))
				{
					raw.Faces.insert(raw.Faces.end(), { i[0], i[1], i[2], i[0], i[2], i[3] });
				}
				else
				{
					raw.Faces.insert(raw.Faces.end(), { i[0], i[1], i[3], i[1], i[2], i[3] });
				}
			}
		}

		// Faces deep inside another piece are never seen. (Not taken out before the thinning, which
		// wants closed surfaces, but they should not cost it any of its faces either.)
		std::vector<bool> buried(raw.Points.size(), false);

		for (std::size_t i = 0; i < raw.Points.size(); ++i)
		{
			for (std::size_t g = 0; g < fields.size() && !buried[i]; ++g)
			{
				buried[i] = g != raw.Group[i] && fields[g].Outside(raw.Points[i]) <= 0.0f && fields[g].Distance(raw.Points[i]) < -0.03f;
			}
		}

		const auto hidden = [&](std::size_t f) { return buried[raw.Faces[f * 3]] && buried[raw.Faces[f * 3 + 1]] && buried[raw.Faces[f * 3 + 2]]; };
		std::size_t seen = 0;

		for (std::size_t f = 0; f < raw.Faces.size() / 3; ++f)
		{
			seen += hidden(f) ? 0u : 1u;
		}

		const std::size_t all = raw.Faces.size() / 3;
		Thin(raw, static_cast<int>(static_cast<double>(triangles) * static_cast<double>(all) / static_cast<double>(std::max<std::size_t>(seen, 1))), worth);

		{
			std::vector<std::uint32_t> kept;

			for (std::size_t f = 0; f < raw.Faces.size() / 3; ++f)
			{
				if (!hidden(f))
				{
					kept.insert(kept.end(), { raw.Faces[f * 3], raw.Faces[f * 3 + 1], raw.Faces[f * 3 + 2] });
				}
			}

			raw.Faces = std::move(kept);
		}

		// Back onto the surface, with its slope and its bones there.
		std::vector<bool> used(raw.Points.size(), false);

		for (const std::uint32_t i : raw.Faces)
		{
			if (!used[i])
			{
				used[i] = true;
				const Field& field = fields[raw.Group[i]];
				const float e = field.Of.Cell * 0.5f;
				glm::vec3& p = raw.Points[i];
				glm::vec3& n = raw.Normals[i];
				n = SlopeAt(field, p, e, n);
				p -= n * std::clamp(field.Distance(p), -e, e);
				n = SlopeAt(field, p, e, n);
				raw.Weights[i] = Weigh(field, p, field.Of.Bleed);
			}
		}

		Tuck(raw, fields, used);
		std::vector<Chart> charts = CutUp(raw, sculpture);
		float area = 0.0f;

		for (const Chart& chart : charts)
		{
			const glm::vec2 size = (chart.High - chart.Low) * chart.Texels;
			area += size.x * size.y;
		}

		const int cells = texels / CellTexels;
		float scale = std::sqrt(1.1f / std::max(area, 1.0e-4f)) * static_cast<float>(cells);

		for (int tries = 0; tries < 70 && !Pack(charts, raw, scale, cells); ++tries)
		{
			scale *= 0.97f;
		}

		// The mesh: a corner for each point and piece.
		Skinned out;
		out.Size = texels;
		out.Data.JointCount = static_cast<std::uint32_t>(sculpture.Bones.Count);
		out.Data.Height = sculpture.Bones.Height;
		std::vector<std::int64_t> corner(raw.Points.size(), -1);
		std::vector<std::uint32_t> of(raw.Points.size(), 0);

		for (std::uint32_t c = 0; c < charts.size(); ++c)
		{
			const Chart& chart = charts[c];

			for (const std::uint32_t f : chart.Faces)
			{
				std::array<std::uint32_t, 3> face{};

				for (std::size_t k = 0; k < 3; ++k)
				{
					const std::uint32_t point = raw.Faces[f * 3 + k];

					if (corner[point] < 0 || of[point] != c)
					{
						const glm::vec3& p = raw.Points[point];
						const glm::vec3& n = raw.Normals[point];
						glm::vec2 at = (Lay(p, chart.Axis) - chart.Low) * scale * chart.Texels;
						at = chart.Turned ? glm::vec2(at.y, at.x) : at;
						at = (at + glm::vec2(chart.At) + glm::vec2(1.5f)) / static_cast<float>(cells);
						corner[point] = static_cast<std::int64_t>(out.Data.Mesh.Vertices.size());
						of[point] = c;
						out.Data.Mesh.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { at.x, at.y });
						out.Data.Influences.push_back(raw.Weights[point]);
						out.Group.push_back(raw.Group[point]);
					}

					face[k] = static_cast<std::uint32_t>(corner[point]);
				}

				out.Data.Mesh.AddTriangle(face[0], face[1], face[2]);
			}
		}

		Engine::ProceduralMeshes::GenerateTangents(out.Data.Mesh);
		out.Triangles = static_cast<int>(out.Data.Mesh.Indices.size() / 3);
		return out;
	}

} // namespace SuperStrikers::Art
