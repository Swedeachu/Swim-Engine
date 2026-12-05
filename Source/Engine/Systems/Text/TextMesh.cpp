#include "Engine/Systems/Text/TextMesh.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string>

namespace Swim::Text
{

	namespace
	{

		using Point = std::array<float, 2>;

		double Cross(const Point& a, const Point& b, const Point& c)
		{
			return (double(b[0]) - a[0]) * (double(c[1]) - a[1]) - (double(b[1]) - a[1]) * (double(c[0]) - a[0]);
		}

		double SignedArea(const FontFace::GlyphContour& contour)
		{
			double area = 0.0;

			for (std::size_t i = 0, j = contour.size() - 1; i < contour.size(); j = i++)
			{
				area += (double(contour[j][0]) - contour[i][0]) * (double(contour[j][1]) + contour[i][1]);
			}

			return area * 0.5; // Positive: counter-clockwise (y up).
		}

		bool InTriangle(const Point& a, const Point& b, const Point& c, const Point& p)
		{
			return Cross(a, b, p) >= 0.0 && Cross(b, c, p) >= 0.0 && Cross(c, a, p) >= 0.0;
		}

		bool InsideContour(const FontFace::GlyphContour& contour, const Point& p)
		{
			bool inside = false;

			for (std::size_t i = 0, j = contour.size() - 1; i < contour.size(); j = i++)
			{
				const Point& a = contour[i];
				const Point& b = contour[j];

				if ((a[1] > p[1]) != (b[1] > p[1]) && p[0] < (b[0] - a[0]) * (p[1] - a[1]) / (b[1] - a[1]) + a[0])
				{
					inside = !inside;
				}
			}

			return inside;
		}

		// One polygon (an outer ring and its holes) as a ring of point indices.
		struct Ring
		{
			std::vector<std::uint32_t> Indices;
		};

		// Joins a hole into the outer ring at a mutually visible pair of vertices (Eberly):
		// the hole's rightmost vertex M, a ray to +x, the nearest outer edge it hits.
		void Bridge(std::vector<std::uint32_t>& outer, const std::vector<std::uint32_t>& hole, const std::vector<Point>& points)
		{
			std::size_t m = 0;

			for (std::size_t i = 1; i < hole.size(); ++i)
			{
				if (points[hole[i]][0] > points[hole[m]][0])
				{
					m = i;
				}
			}

			const Point& mp = points[hole[m]];
			double nearest = 1.0e30;
			std::size_t edge = outer.size();
			Point hit{};

			for (std::size_t i = 0; i < outer.size(); ++i)
			{
				const Point& a = points[outer[i]];
				const Point& b = points[outer[(i + 1) % outer.size()]];

				if ((a[1] > mp[1]) == (b[1] > mp[1]))
				{
					continue; // Does not cross the ray's line.
				}

				const double t = (double(mp[1]) - a[1]) / (double(b[1]) - a[1]);

				if (t < 0.0 || t > 1.0)
				{
					continue;
				}

				const double x = a[0] + t * (double(b[0]) - a[0]);

				if (x >= mp[0] && x - mp[0] < nearest)
				{
					nearest = x - mp[0];
					edge = i;
					hit = { static_cast<float>(x), mp[1] };
				}
			}

			std::size_t p = 0;

			if (edge == outer.size())
			{
				// No hit (a hole outside its outer ring): bridge to the nearest vertex.
				double best = 1.0e30;

				for (std::size_t i = 0; i < outer.size(); ++i)
				{
					const double dx = double(points[outer[i]][0]) - mp[0];
					const double dy = double(points[outer[i]][1]) - mp[1];

					if (dx * dx + dy * dy < best)
					{
						best = dx * dx + dy * dy;
						p = i;
					}
				}
			}
			else
			{
				const std::size_t a = edge;
				const std::size_t b = (edge + 1) % outer.size();
				p = points[outer[a]][0] > points[outer[b]][0] ? a : b;
				const Point& pp = points[outer[p]];

				// A reflex outer vertex inside (M, hit, P) blocks the view: take the one at the
				// smallest angle from the ray.
				double bestAngle = 1.0e30;
				double bestDistance = 1.0e30;
				const bool ccw = Cross(mp, hit, pp) >= 0.0;

				for (std::size_t i = 0; i < outer.size(); ++i)
				{
					const Point& r = points[outer[i]];

					if (i == p || (r[0] == pp[0] && r[1] == pp[1]))
					{
						continue;
					}

					const Point& prev = points[outer[(i + outer.size() - 1) % outer.size()]];
					const Point& next = points[outer[(i + 1) % outer.size()]];

					if (Cross(prev, r, next) > 0.0)
					{
						continue; // Convex.
					}

					const bool inside = ccw ? InTriangle(mp, hit, pp, r) : InTriangle(mp, pp, hit, r);

					if (!inside)
					{
						continue;
					}

					const double dx = double(r[0]) - mp[0];
					const double dy = double(r[1]) - mp[1];
					const double angle = std::abs(std::atan2(dy, dx));
					const double distance = dx * dx + dy * dy;

					if (angle < bestAngle - 1.0e-12 || (std::abs(angle - bestAngle) <= 1.0e-12 && distance < bestDistance))
					{
						bestAngle = angle;
						bestDistance = distance;
						p = i;
					}
				}
			}

			// outer[..p], M, the hole round to M again, P again, outer[p+1..].
			std::vector<std::uint32_t> joined;
			joined.reserve(outer.size() + hole.size() + 2);
			joined.insert(joined.end(), outer.begin(), outer.begin() + static_cast<std::ptrdiff_t>(p) + 1);

			for (std::size_t i = 0; i <= hole.size(); ++i)
			{
				joined.push_back(hole[(m + i) % hole.size()]);
			}

			joined.push_back(outer[p]);
			joined.insert(joined.end(), outer.begin() + static_cast<std::ptrdiff_t>(p) + 1, outer.end());
			outer = std::move(joined);
		}

		// Ear clipping of one counter-clockwise ring (bridges may repeat points).
		void ClipEars(std::vector<std::uint32_t> ring, const std::vector<Point>& points, std::vector<std::uint32_t>& out)
		{
			// Each pass clips or drops a vertex, or fans the rest and returns.
			const std::size_t limit = ring.size() + 16;
			std::size_t guard = 0;

			while (ring.size() > 3 && guard < limit)
			{
				bool clipped = false;

				for (std::size_t i = 0; i < ring.size(); ++i)
				{
					const std::uint32_t ia = ring[(i + ring.size() - 1) % ring.size()];
					const std::uint32_t ib = ring[i];
					const std::uint32_t ic = ring[(i + 1) % ring.size()];
					const Point& a = points[ia];
					const Point& b = points[ib];
					const Point& c = points[ic];

					if (Cross(a, b, c) <= 0.0)
					{
						continue;
					}

					bool empty = true;

					for (std::size_t j = 0; j < ring.size() && empty; ++j)
					{
						const Point& p = points[ring[j]];

						if ((p[0] == a[0] && p[1] == a[1]) || (p[0] == b[0] && p[1] == b[1]) || (p[0] == c[0] && p[1] == c[1]))
						{
							continue;
						}

						const Point& prev = points[ring[(j + ring.size() - 1) % ring.size()]];
						const Point& next = points[ring[(j + 1) % ring.size()]];

						if (Cross(prev, p, next) <= 0.0 && InTriangle(a, b, c, p))
						{
							empty = false;
						}
					}

					if (empty)
					{
						out.insert(out.end(), { ia, ib, ic });
						ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
						clipped = true;
						break;
					}
				}

				++guard;

				if (!clipped)
				{
					// Degenerate rest (collinear or self-touching): drop a flat vertex, else fan it.
					bool dropped = false;

					for (std::size_t i = 0; i < ring.size(); ++i)
					{
						const Point& a = points[ring[(i + ring.size() - 1) % ring.size()]];
						const Point& c = points[ring[(i + 1) % ring.size()]];

						if (std::abs(Cross(a, points[ring[i]], c)) <= 1.0e-12)
						{
							ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
							dropped = true;
							break;
						}
					}

					if (!dropped)
					{
						for (std::size_t i = 1; i + 1 < ring.size(); ++i)
						{
							if (Cross(points[ring[0]], points[ring[i]], points[ring[i + 1]]) > 0.0)
							{
								out.insert(out.end(), { ring[0], ring[i], ring[i + 1] });
							}
						}

						return;
					}
				}
			}

			if (ring.size() == 3 && Cross(points[ring[0]], points[ring[1]], points[ring[2]]) > 0.0)
			{
				out.insert(out.end(), { ring[0], ring[1], ring[2] });
			}
		}

	} // namespace

	TitleLayout LayOutTitle(const FontFace& face, std::string_view utf8, const TitleLayoutDesc& desc)
	{
		TitleLayout layout;
		const float size = desc.Size > 0.0f && std::isfinite(desc.Size) ? desc.Size : 1.0f;
		const FontMetrics metrics = face.GetMetrics(size);
		float baseline = 0.0f;
		bool first = true;
		std::size_t start = 0;

		while (start <= utf8.size())
		{
			const std::size_t end = std::min(utf8.find('\n', start), utf8.size());
			const std::string_view line = utf8.substr(start, end - start);
			const ShapedRun run = face.Shape(line, size);
			float x = 0.0f;
			std::vector<TitleGlyph> glyphs;

			for (const ShapedGlyph& g : run.Glyphs)
			{
				glyphs.push_back({ g.Glyph, x + g.OffsetX, baseline + g.OffsetY });
				x += g.AdvanceX + desc.Tracking * size;
			}

			const float width = std::max(x - (run.Glyphs.empty() ? 0.0f : desc.Tracking * size), 0.0f);
			const float shift = desc.Align == TitleAlign::Left ? 0.0f : desc.Align == TitleAlign::Right ? -width : -width * 0.5f;

			for (TitleGlyph& g : glyphs)
			{
				g.X += shift;
				layout.Glyphs.push_back(g);
			}

			if (first)
			{
				layout.Left = shift;
				layout.Right = shift + width;
				layout.Top = baseline + metrics.Ascender;
				first = false;
			}

			layout.Left = std::min(layout.Left, shift);
			layout.Right = std::max(layout.Right, shift + width);
			layout.Bottom = baseline + metrics.Descender;

			if (end >= utf8.size())
			{
				break;
			}

			baseline -= desc.LineSpacing * size;
			start = end + 1;
		}

		return layout;
	}

	std::vector<std::uint32_t> TriangulateContours(const std::vector<FontFace::GlyphContour>& contours)
	{
		std::vector<Point> points;
		std::vector<std::vector<std::uint32_t>> rings;
		std::vector<double> areas;

		for (const auto& contour : contours)
		{
			std::vector<std::uint32_t> ring(contour.size());
			std::iota(ring.begin(), ring.end(), static_cast<std::uint32_t>(points.size()));
			points.insert(points.end(), contour.begin(), contour.end());
			rings.push_back(std::move(ring));
			areas.push_back(contour.size() >= 3 ? SignedArea(contour) : 0.0);
		}

		// Each hole belongs to the smallest outer ring that contains it.
		std::vector<std::vector<std::size_t>> holesOf(contours.size());

		for (std::size_t h = 0; h < contours.size(); ++h)
		{
			if (areas[h] >= 0.0 || contours[h].empty())
			{
				continue;
			}

			std::size_t owner = contours.size();

			for (std::size_t o = 0; o < contours.size(); ++o)
			{
				if (areas[o] > 0.0 && InsideContour(contours[o], contours[h][0]) && (owner == contours.size() || areas[o] < areas[owner]))
				{
					owner = o;
				}
			}

			if (owner < contours.size())
			{
				holesOf[owner].push_back(h);
			}
		}

		std::vector<std::uint32_t> triangles;

		for (std::size_t o = 0; o < contours.size(); ++o)
		{
			if (areas[o] <= 0.0)
			{
				continue;
			}

			std::vector<std::uint32_t> ring = rings[o];
			std::vector<std::size_t>& holes = holesOf[o];
			const auto maxX = [&](std::size_t h)
			{
				float x = -1.0e30f;

				for (const Point& p : contours[h])
				{
					x = std::max(x, p[0]);
				}

				return x;
			};

			// Rightmost holes first, so each bridge sees the ones already joined.
			std::sort(holes.begin(), holes.end(),
				[&](std::size_t a, std::size_t b)
				{
					return maxX(a) > maxX(b);
				});

			for (const std::size_t h : holes)
			{
				Bridge(ring, rings[h], points);
			}

			ClipEars(std::move(ring), points, triangles);
		}

		return triangles;
	}

	TextMeshData ExtrudeText(const FontFace& face, std::string_view utf8, const ExtrudeDesc& desc)
	{
		TextMeshData mesh;
		const TitleLayout layout = LayOutTitle(face, utf8, desc.Layout);
		const float size = desc.Layout.Size > 0.0f && std::isfinite(desc.Layout.Size) ? desc.Layout.Size : 1.0f;
		const float half = std::max(desc.Depth, 0.0f) * size * 0.5f;
		const float width = std::max(layout.Right - layout.Left, 1.0e-6f);
		const float height = std::max(layout.Top - layout.Bottom, 1.0e-6f);
		const float smooth = std::cos(std::clamp(desc.SmoothAngle, 0.0f, 180.0f) * 3.14159265f / 180.0f);

		const auto vertex = [&](float x, float y, float z, std::array<float, 3> n, std::array<float, 2> uv)
		{
			mesh.Positions.push_back({ x, y, z });
			mesh.Normals.push_back(n);
			mesh.Uvs.push_back(uv);
			return static_cast<std::uint32_t>(mesh.Positions.size() - 1);
		};

		for (const TitleGlyph& glyph : layout.Glyphs)
		{
			std::vector<FontFace::GlyphContour> contours = face.GetOutline(glyph.Glyph, desc.Tolerance);

			if (contours.empty())
			{
				continue;
			}

			for (auto& contour : contours)
			{
				for (Point& p : contour)
				{
					p = { glyph.X + p[0] * size, glyph.Y + p[1] * size };
				}
			}

			const std::vector<std::uint32_t> caps = TriangulateContours(contours);
			std::vector<Point> flat;

			for (const auto& contour : contours)
			{
				flat.insert(flat.end(), contour.begin(), contour.end());
			}

			// Front (+z) and back (-z) caps.
			const auto uvOf = [&](const Point& p) -> std::array<float, 2>
			{
				return { (p[0] - layout.Left) / width, (layout.Top - p[1]) / height };
			};
			const auto front = static_cast<std::uint32_t>(mesh.Positions.size());

			for (const Point& p : flat)
			{
				vertex(p[0], p[1], half, { 0.0f, 0.0f, 1.0f }, uvOf(p));
			}

			const auto back = static_cast<std::uint32_t>(mesh.Positions.size());

			for (const Point& p : flat)
			{
				vertex(p[0], p[1], -half, { 0.0f, 0.0f, -1.0f }, uvOf(p));
			}

			for (std::size_t i = 0; i + 2 < caps.size(); i += 3)
			{
				mesh.Indices.insert(mesh.Indices.end(), { front + caps[i], front + caps[i + 1], front + caps[i + 2] });
				mesh.Indices.insert(mesh.Indices.end(), { back + caps[i], back + caps[i + 2], back + caps[i + 1] });
			}

			if (half <= 0.0f)
			{
				continue;
			}

			// Side walls: outward normals (dy, -dx) for counter-clockwise outer rings and
			// clockwise holes alike, shared at corners flatter than SmoothAngle.
			for (const auto& contour : contours)
			{
				const std::size_t n = contour.size();
				std::vector<std::array<float, 2>> normals(n);
				float run = 0.0f;

				for (std::size_t i = 0; i < n; ++i)
				{
					const Point& a = contour[i];
					const Point& b = contour[(i + 1) % n];
					const float dx = b[0] - a[0];
					const float dy = b[1] - a[1];
					const float length = std::max(std::sqrt(dx * dx + dy * dy), 1.0e-9f);
					normals[i] = { dy / length, -dx / length };
				}

				const auto cornerNormal = [&](std::size_t edge, std::size_t corner) -> std::array<float, 3>
				{
					// The edge's normal, averaged with its neighbour at a smooth corner.
					const std::size_t other = corner == edge ? (edge + n - 1) % n : (edge + 1) % n;
					const auto& e = normals[edge];
					const auto& o = normals[other];

					if (e[0] * o[0] + e[1] * o[1] >= smooth)
					{
						const float x = e[0] + o[0];
						const float y = e[1] + o[1];
						const float length = std::max(std::sqrt(x * x + y * y), 1.0e-9f);
						return { x / length, y / length, 0.0f };
					}

					return { e[0], e[1], 0.0f };
				};

				for (std::size_t i = 0; i < n; ++i)
				{
					const std::size_t j = (i + 1) % n;
					const Point& a = contour[i];
					const Point& b = contour[j];
					const float length = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]));
					const auto na = cornerNormal(i, i);
					const auto nb = cornerNormal(i, j);
					const float u0 = run / size;
					const float u1 = (run + length) / size;
					run += length;
					const std::uint32_t af = vertex(a[0], a[1], half, na, { u0, 0.0f });
					const std::uint32_t ab = vertex(a[0], a[1], -half, na, { u0, 1.0f });
					const std::uint32_t bb = vertex(b[0], b[1], -half, nb, { u1, 1.0f });
					const std::uint32_t bf = vertex(b[0], b[1], half, nb, { u1, 0.0f });
					mesh.Indices.insert(mesh.Indices.end(), { af, ab, bb, af, bb, bf });
				}
			}
		}

		return mesh;
	}

} // namespace Swim::Text
