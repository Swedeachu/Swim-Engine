#include "Engine/Systems/Renderer/Runtime/SculptMesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace Engine::Sculpt
{

	namespace
	{

		// A cubic through four values that never overshoots them (Fritsch-Carlson).
		float Through(float x0, float x1, float x2, float x3, float y0, float y1, float y2, float y3, float x)
		{
			const float h = std::max(x2 - x1, 1e-5f);
			const float d = (y2 - y1) / h;
			const float before = (y1 - y0) / std::max(x1 - x0, 1e-5f);
			const float after = (y3 - y2) / std::max(x3 - x2, 1e-5f);
			const float m1 = before * d <= 0.0f ? 0.0f : 2.0f * before * d / (before + d);
			const float m2 = after * d <= 0.0f ? 0.0f : 2.0f * after * d / (after + d);
			const float t = std::clamp((x - x1) / h, 0.0f, 1.0f);
			const float t2 = t * t;
			const float t3 = t2 * t;
			return (2.0f * t3 - 3.0f * t2 + 1.0f) * y1 + (t3 - 2.0f * t2 + t) * h * m1 + (3.0f * t2 - 2.0f * t3) * y2 + (t3 - t2) * h * m2;
		}

		float SoftMin(float a, float b, float k)
		{
			const float h = std::max(k - std::abs(a - b), 0.0f) / std::max(k, 1e-5f);
			return std::min(a, b) - h * h * k * 0.25f;
		}

	} // namespace

	Shape Ellipsoid(const glm::vec3& centre, const glm::vec3& radii)
	{
		return { [=](const glm::vec3& p)
			{
				const glm::vec3 q = p - centre;
				const float k0 = glm::length(q / radii);
				const float k1 = glm::length(q / (radii * radii));
				return k1 > 1e-6f ? k0 * (k0 - 1.0f) / k1 : -std::min({ radii.x, radii.y, radii.z });
			},
			centre - radii, centre + radii };
	}

	Shape Limb(const glm::vec3& a, const glm::vec3& b, float ra, float rb)
	{
		const float widest = std::max(ra, rb);
		return { [=](const glm::vec3& p)
			{
				const glm::vec3 d = b - a;
				const float t = std::clamp(glm::dot(p - a, d) / std::max(glm::dot(d, d), 1e-6f), 0.0f, 1.0f);
				return glm::length(p - a - d * t) - glm::mix(ra, rb, t);
			},
			glm::min(a, b) - glm::vec3(widest), glm::max(a, b) + glm::vec3(widest) };
	}

	Shape RoundBox(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& turn, float round)
	{
		const glm::mat3 back = glm::transpose(turn);
		const glm::vec3 reach = glm::abs(turn[0]) * half.x + glm::abs(turn[1]) * half.y + glm::abs(turn[2]) * half.z;
		return { [=](const glm::vec3& p)
			{
				const glm::vec3 q = glm::abs(back * (p - centre)) - half + glm::vec3(round);
				return glm::length(glm::max(q, glm::vec3(0.0f))) + std::min(std::max({ q.x, q.y, q.z }), 0.0f) - round;
			},
			centre - reach, centre + reach };
	}

	Shape Body(std::vector<Rib> ribs, float square)
	{
		glm::vec3 low(0.0f, 1e9f, ribs.front().Z);
		glm::vec3 high(0.0f, -1e9f, ribs.back().Z);

		for (const Rib& rib : ribs)
		{
			high.x = std::max(high.x, rib.HalfWidth);
			low.y = std::min(low.y, rib.Bottom);
			high.y = std::max(high.y, rib.Top);
		}

		low.x = -high.x;
		return { [ribs = std::move(ribs), square](const glm::vec3& p)
			{
				const int last = static_cast<int>(ribs.size()) - 1;
				const float z = std::clamp(p.z, ribs.front().Z, ribs.back().Z);
				int k = 0;

				while (k < last - 1 && z > ribs[static_cast<std::size_t>(k + 1)].Z)
				{
					++k;
				}

				const auto at = [&](int i) -> const Rib& { return ribs[static_cast<std::size_t>(std::clamp(i, 0, last))]; };
				const Rib &a = at(k - 1), &b = at(k), &c = at(k + 1), &d = at(k + 2);
				const auto value = [&](float Rib::* what)
				{ return Through(k > 0 ? a.Z : b.Z - (c.Z - b.Z), b.Z, c.Z, k + 2 <= last ? d.Z : c.Z + (c.Z - b.Z), a.*what, b.*what, c.*what, d.*what, z); };
				const float top = value(&Rib::Top);
				const float bottom = value(&Rib::Bottom);
				const float w = std::max(value(&Rib::HalfWidth), 1e-3f);
				const float h = std::max((top - bottom) * 0.5f, 1e-3f);
				const glm::vec2 q(std::abs(p.x), std::abs(p.y - (top + bottom) * 0.5f));
				const float n = std::pow(std::pow(q.x / w, square) + std::pow(q.y / h, square), 1.0f / square);
				// How far that is out there: exact on the axes, close enough between.
				const float r = glm::length(q);
				const float side = n > 1e-4f ? r * (1.0f - 1.0f / n) : -std::min(w, h);
				const float end = std::abs(p.z - z);
				return end > 0.0f ? glm::length(glm::vec2(end, std::max(side, 0.0f))) : std::max(side, -std::min(w, h)) * 0.92f;
			},
			low, high };
	}

	Shape Fin(const glm::vec3& rootFront, const glm::vec3& rootBack, const glm::vec3& tipFront, const glm::vec3& tipBack, float thick, float sweep)
	{
		const glm::vec3 rootMid = (rootFront + rootBack) * 0.5f;
		const glm::vec3 tipMid = (tipFront + tipBack) * 0.5f;
		const glm::vec3 chord = glm::normalize(rootBack - rootFront);
		glm::vec3 span = tipMid - rootMid;
		span = glm::normalize(span - chord * glm::dot(span, chord));
		const glm::vec3 face = glm::cross(chord, span);
		const float length = glm::dot(tipMid - rootMid, span);
		const auto edge = [=](const glm::vec3& p) { return glm::dot(p - rootMid, chord); };
		const float f0 = edge(rootFront), b0 = edge(rootBack), f1 = edge(tipFront), b1 = edge(tipBack);
		const glm::vec3 room(thick + std::abs(sweep));
		return { [=](const glm::vec3& p)
			{
				const glm::vec3 q = p - rootMid;
				const float s = glm::dot(q, span) / length;
				const float t = std::clamp(s, 0.0f, 1.0f);
				const float bow = sweep * 4.0f * t * (1.0f - t);
				const float front = glm::mix(f0, f1, t) - bow;
				const float back = glm::mix(b0, b1, t) - bow * 0.35f;
				const float wide = std::max(back - front, 1e-3f);
				const float along = glm::dot(q, chord);
				const float u = std::clamp((along - front) / wide, 0.0f, 1.0f);
				// An aerofoil: fullest a third of the way back, sharp behind, round in front.
				const float full = u < 0.32f ? std::sqrt(std::max(1.0f - (1.0f - u / 0.32f) * (1.0f - u / 0.32f), 0.0f)) : 1.0f - std::pow((u - 0.32f) / 0.68f, 1.7f);
				const float half = thick * 0.5f * full * (1.0f - 0.62f * t) * std::sqrt(std::max(1.0f - std::pow(t, 6.0f), 0.0f));
				const float off = glm::dot(q, face);
				const glm::vec3 out(std::max(std::max(front - along, along - back), 0.0f), std::max(std::max(-s, s - 1.0f), 0.0f) * length, std::max(std::abs(off) - half, 0.0f));
				const float d = glm::length(out);
				// As thin as this inside, whatever the way out.
				return (d > 0.0f ? d : std::max(std::abs(off) - half, -half)) * 0.9f - 0.006f;
			},
			glm::min(glm::min(rootFront, rootBack), glm::min(tipFront, tipBack)) - room, glm::max(glm::max(rootFront, rootBack), glm::max(tipFront, tipBack)) + room };
	}

	Shape Blend(Shape a, Shape b, float soft)
	{
		const glm::vec3 low = glm::min(a.Min, b.Min) - glm::vec3(soft * 0.25f);
		const glm::vec3 high = glm::max(a.Max, b.Max) + glm::vec3(soft * 0.25f);
		return { [a = std::move(a), b = std::move(b), soft](const glm::vec3& p)
			{
				// Far from b's box it cannot matter: most of a big model is far from most of its parts.
				const float d = a.Distance(p);
				const glm::vec3 off = glm::max(glm::max(b.Min - p, p - b.Max), glm::vec3(0.0f));
				const float reach = d + soft;
				return reach < 0.0f || glm::dot(off, off) > reach * reach ? d : SoftMin(d, b.Distance(p), soft);
			},
			low, high };
	}

	Shape Carve(Shape a, Shape b, float soft)
	{
		const glm::vec3 low = a.Min;
		const glm::vec3 high = a.Max;
		return { [a = std::move(a), b = std::move(b), soft](const glm::vec3& p) { return -SoftMin(-a.Distance(p), b.Distance(p), soft); }, low, high };
	}

	Shape Mirrored(Shape shape)
	{
		const float wide = std::max(std::abs(shape.Min.x), std::abs(shape.Max.x));
		const glm::vec3 low(-wide, shape.Min.y, shape.Min.z);
		const glm::vec3 high(wide, shape.Max.y, shape.Max.z);
		return { [shape = std::move(shape)](const glm::vec3& p) { return shape.Distance({ std::abs(p.x), p.y, p.z }); }, low, high };
	}

	Skin MakeSkin(const Shape& shape, float cell)
	{
		// Surface nets: one point in each cell the surface runs through, a face across each edge it
		// cuts. Worked in blocks, and those the surface is nowhere near are passed over.
		constexpr int Block = 8;
		Skin skin;
		const glm::vec3 low = shape.Min - glm::vec3(cell * 1.5f);
		const glm::ivec3 count = glm::ivec3(glm::ceil((shape.Max + glm::vec3(cell * 1.5f) - low) / cell / static_cast<float>(Block))) * Block;
		const auto place = [&](int x, int y, int z) { return low + glm::vec3(x, y, z) * cell; };
		const auto key = [&](int x, int y, int z) { return (static_cast<std::uint64_t>(z) * static_cast<std::uint64_t>(count.y + 1) + static_cast<std::uint64_t>(y)) * static_cast<std::uint64_t>(count.x + 1) + static_cast<std::uint64_t>(x); };
		std::unordered_map<std::uint64_t, std::uint32_t> points;
		struct Cut
		{
			glm::ivec3 At;
			int Axis;
			bool Flip;
		};
		std::vector<Cut> cuts;
		std::vector<float> d(static_cast<std::size_t>((Block + 1) * (Block + 1) * (Block + 1)));
		const auto corner = [](int x, int y, int z) { return static_cast<std::size_t>((z * (Block + 1) + y) * (Block + 1) + x); };

		for (int bz = 0; bz < count.z; bz += Block)
		{
			for (int by = 0; by < count.y; by += Block)
			{
				for (int bx = 0; bx < count.x; bx += Block)
				{
					const float middle = shape.Distance(place(bx, by, bz) + glm::vec3(cell * Block * 0.5f));

					if (std::abs(middle) > cell * Block * 1.25f)
					{
						continue;
					}

					for (int z = 0; z <= Block; ++z)
					{
						for (int y = 0; y <= Block; ++y)
						{
							for (int x = 0; x <= Block; ++x)
							{
								d[corner(x, y, z)] = shape.Distance(place(bx + x, by + y, bz + z));
							}
						}
					}

					for (int z = 0; z < Block; ++z)
					{
						for (int y = 0; y < Block; ++y)
						{
							for (int x = 0; x < Block; ++x)
							{
								const float here = d[corner(x, y, z)];
								const std::array<float, 3> next{ d[corner(x + 1, y, z)], d[corner(x, y + 1, z)], d[corner(x, y, z + 1)] };

								for (int axis = 0; axis < 3; ++axis)
								{
									if ((here < 0.0f) != (next[static_cast<std::size_t>(axis)] < 0.0f))
									{
										cuts.push_back({ { bx + x, by + y, bz + z }, axis, here < 0.0f });
									}
								}

								glm::vec3 sum(0.0f);
								int crossed = 0;

								for (int e = 0; e < 12; ++e)
								{
									const int axis = e / 4;
									glm::ivec3 a(0);
									a[(axis + 1) % 3] = e & 1;
									a[(axis + 2) % 3] = (e >> 1) & 1;
									glm::ivec3 b = a;
									b[axis] = 1;
									const float da = d[corner(x + a.x, y + a.y, z + a.z)];
									const float db = d[corner(x + b.x, y + b.y, z + b.z)];

									if ((da < 0.0f) != (db < 0.0f))
									{
										sum += glm::mix(glm::vec3(a), glm::vec3(b), da / (da - db));
										++crossed;
									}
								}

								if (crossed > 0)
								{
									points.emplace(key(bx + x, by + y, bz + z), static_cast<std::uint32_t>(skin.Positions.size()));
									skin.Positions.push_back(place(bx + x, by + y, bz + z) + sum / static_cast<float>(crossed) * cell);
								}
							}
						}
					}
				}
			}
		}

		// Onto the surface itself, and the way it faces there.
		skin.Normals.reserve(skin.Positions.size());

		for (glm::vec3& p : skin.Positions)
		{
			const auto slope = [&](const glm::vec3& q)
			{
				const float e = cell * 0.35f;
				return glm::vec3(shape.Distance(q + glm::vec3(e, 0, 0)) - shape.Distance(q - glm::vec3(e, 0, 0)), shape.Distance(q + glm::vec3(0, e, 0)) - shape.Distance(q - glm::vec3(0, e, 0)),
						   shape.Distance(q + glm::vec3(0, 0, e)) - shape.Distance(q - glm::vec3(0, 0, e))) /
					(2.0f * e);
			};
			glm::vec3 n = slope(p);

			if (const float steep = glm::length(n); steep > 1e-3f)
			{
				p -= n / steep * std::clamp(shape.Distance(p) / std::max(steep, 0.5f), -cell * 0.5f, cell * 0.5f);
				n = slope(p);
			}

			skin.Normals.push_back(glm::length(n) > 1e-4f ? glm::normalize(n) : glm::vec3(0, 1, 0));
		}

		for (const Cut& cut : cuts)
		{
			glm::ivec3 u(0), v(0);
			u[(cut.Axis + 1) % 3] = 1;
			v[(cut.Axis + 2) % 3] = 1;
			const std::array<glm::ivec3, 4> around{ cut.At - u - v, cut.At - v, cut.At, cut.At - u };
			std::array<std::uint32_t, 4> face{};
			bool whole = true;

			for (std::size_t k = 0; k < 4 && whole; ++k)
			{
				const glm::ivec3& c = around[k];
				const auto found = c.x < 0 || c.y < 0 || c.z < 0 ? points.end() : points.find(key(c.x, c.y, c.z));
				whole = found != points.end();
				face[k] = whole ? found->second : 0u;
			}

			if (whole)
			{
				if (!cut.Flip)
				{
					std::swap(face[1], face[3]);
				}

				skin.Quads.insert(skin.Quads.end(), face.begin(), face.end());
			}
		}

		return skin;
	}

} // namespace Engine::Sculpt
