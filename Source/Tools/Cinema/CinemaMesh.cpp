#include "Tools/Cinema/CinemaMesh.h"

#include <algorithm>
#include <cmath>

namespace Cinema
{

	namespace
	{

		constexpr float Pi = 3.14159265f;

		void Frame(const glm::vec3& axis, glm::vec3& u, glm::vec3& v)
		{
			u = glm::normalize(glm::cross(std::abs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0), axis));
			v = glm::cross(axis, u);
		}

	} // namespace

	std::uint32_t PackNormal(const glm::vec3& normal, std::uint32_t top)
	{
		const auto n = normal / (std::abs(normal.x) + std::abs(normal.y) + std::abs(normal.z));
		glm::vec2 o(n.x, n.y);

		if (n.z < 0.0f)
		{
			o = { (1.0f - std::abs(n.y)) * (n.x >= 0.0f ? 1.0f : -1.0f), (1.0f - std::abs(n.x)) * (n.y >= 0.0f ? 1.0f : -1.0f) };
		}

		const auto pack = [](float value) { return static_cast<std::uint32_t>(std::lround((value * 0.5f + 0.5f) * 4095.0f)); };
		return pack(o.x) | (pack(o.y) << 12) | (top << 24);
	}

	void Mesh::Box(const glm::vec3& low, const glm::vec3& high, float bevel, std::uint32_t material)
	{
		// Every face is a 4x4 grid whose outer strips are the bevels, bent halfway round.
		const float bend = bevel * (1.0f - 0.7071f);

		for (int face = 0; face < 6; ++face)
		{
			const int axis = face / 2;
			const int a = (axis + 1) % 3;
			const int b = (axis + 2) % 3;
			const float side = face % 2 ? 1.0f : -1.0f;
			const auto first = static_cast<std::uint32_t>(Vertices.size());

			for (int j = 0; j < 4; ++j)
			{
				for (int i = 0; i < 4; ++i)
				{
					const auto along = [&](int k, int which)
					{
						const float cut[4] = { low[which] + bend, low[which] + bevel, high[which] - bevel, high[which] - bend };
						return cut[k];
					};
					const bool edgeA = i == 0 || i == 3;
					const bool edgeB = j == 0 || j == 3;
					glm::vec3 p;
					p[a] = along(i, a);
					p[b] = along(j, b);
					p[axis] = (side > 0.0f ? high[axis] : low[axis]) - side * (edgeA || edgeB ? bend : 0.0f);
					glm::vec3 n(0.0f);
					n[axis] = side;
					n[a] = edgeA ? (i ? 1.0f : -1.0f) : 0.0f;
					n[b] = edgeB ? (j ? 1.0f : -1.0f) : 0.0f;
					Vertices.push_back({ p, PackNormal(glm::normalize(n), material) });
				}
			}

			for (int j = 0; j < 3; ++j)
			{
				for (int i = 0; i < 3; ++i)
				{
					const std::uint32_t q = first + static_cast<std::uint32_t>(j * 4 + i);
					const std::uint32_t quad[6] = { q, q + 1, q + 5, q, q + 5, q + 4 };

					for (int k = 0; k < 6; ++k)
					{
						Indices.push_back(quad[side > 0.0f ? k : 5 - k]);
					}
				}
			}
		}
	}

	void Mesh::Ring(
		const glm::vec3& center, const glm::vec3& u, const glm::vec3& v, float radius, const glm::vec3& along, float lean, int sides, std::uint32_t material)
	{
		for (int i = 0; i < sides; ++i)
		{
			const float angle = 2.0f * Pi * float(i) / float(sides);
			const auto out = u * std::cos(angle) + v * std::sin(angle);
			Vertices.push_back({ center + out * radius, PackNormal(glm::normalize(out * std::cos(lean) + along * std::sin(lean)), material) });
		}
	}

	void Mesh::Bridge(std::uint32_t first, std::uint32_t second, int sides)
	{
		for (int i = 0; i < sides; ++i)
		{
			const auto a = first + static_cast<std::uint32_t>(i);
			const auto b = first + static_cast<std::uint32_t>((i + 1) % sides);
			const auto c = second + static_cast<std::uint32_t>(i);
			const auto d = second + static_cast<std::uint32_t>((i + 1) % sides);
			Indices.insert(Indices.end(), { a, b, d, a, d, c });
		}
	}

	void Mesh::Cylinder(const glm::vec3& from, const glm::vec3& to, float radius, float bevel, std::uint32_t material, int sides)
	{
		const auto axis = glm::normalize(to - from);
		glm::vec3 u;
		glm::vec3 v;
		Frame(axis, u, v);
		bevel = std::min(bevel, radius * 0.9f);
		std::uint32_t previous = 0;
		int rings = 0;
		const auto ring = [&](const glm::vec3& center, float r, float lean)
		{
			const auto start = static_cast<std::uint32_t>(Vertices.size());
			Ring(center, u, v, r, axis, lean, sides, material);

			if (rings++)
			{
				Bridge(previous, start, sides);
			}

			previous = start;
		};
		ring(from, 1e-4f, -Pi / 2);
		ring(from, radius - bevel, -Pi / 2);

		for (int i = 1; i <= 4; ++i)
		{
			const float a = Pi / 2 * float(i) / 4.0f;
			ring(from + axis * (bevel * (1.0f - std::sin(a))), radius - bevel + bevel * std::sin(a), a - Pi / 2);
		}

		for (int i = 0; i <= 4; ++i)
		{
			const float a = Pi / 2 * float(i) / 4.0f;
			ring(to - axis * (bevel * (1.0f - std::sin(a))), radius - bevel + bevel * std::cos(a), a);
		}

		ring(to, 1e-4f, Pi / 2);
	}

	void Mesh::Bolt(const glm::vec3& at, const glm::vec3& axis, float radius, float turn, std::uint32_t material)
	{
		Cylinder(at, at + axis * (radius * 0.22f), radius * 1.45f, radius * 0.06f, material, 28);
		glm::vec3 u;
		glm::vec3 v;
		Frame(axis, u, v);
		const auto base = at + axis * (radius * 0.2f);
		const float height = radius * 0.72f;
		glm::vec3 corner[7];

		for (int i = 0; i < 7; ++i)
		{
			const float a = turn + 2.0f * Pi * float(i) / 6.0f;
			corner[i] = (u * std::cos(a) + v * std::sin(a)) * radius;
		}

		const auto triangle = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
		{
			const auto n = PackNormal(glm::normalize(glm::cross(b - a, c - a)), material);

			for (const auto& p : { a, b, c })
			{
				Indices.push_back(static_cast<std::uint32_t>(Vertices.size()));
				Vertices.push_back({ p, n });
			}
		};
		const auto top = base + axis * height;

		for (int i = 0; i < 6; ++i)
		{
			const auto shoulder = axis * (height * 0.84f);
			const auto a = base + corner[i];
			const auto b = base + corner[i + 1];
			triangle(a, b, b + shoulder);
			triangle(a, b + shoulder, a + shoulder);
			triangle(a + shoulder, b + shoulder, top + corner[i + 1] * 0.84f);
			triangle(a + shoulder, top + corner[i + 1] * 0.84f, top + corner[i] * 0.84f);
			triangle(top, top + corner[i] * 0.84f, top + corner[i + 1] * 0.84f);
		}
	}

	void Mesh::Sweep(std::span<const glm::vec3> path, float radius, std::uint32_t material, int sides, bool closed)
	{
		const int count = static_cast<int>(path.size());

		if (count < 2)
		{
			return;
		}

		const auto tangent = [&](int i)
		{
			const auto a = closed ? path[(i + count - 1) % count] : path[std::max(i - 1, 0)];
			const auto b = closed ? path[(i + 1) % count] : path[std::min(i + 1, count - 1)];
			return glm::normalize(b - a);
		};
		glm::vec3 u;
		glm::vec3 v;
		Frame(tangent(0), u, v);
		std::uint32_t first = 0;
		std::uint32_t previous = 0;
		int rings = 0;
		const auto ring = [&](const glm::vec3& center, const glm::vec3& along, float r, float lean)
		{
			// Carry the frame along without twisting it.
			u = glm::normalize(u - along * glm::dot(u, along));
			v = glm::cross(along, u);
			const auto start = static_cast<std::uint32_t>(Vertices.size());
			Ring(center, u, v, r, along, lean, sides, material);

			if (rings++)
			{
				Bridge(previous, start, sides);
			}
			else
			{
				first = start;
			}

			previous = start;
		};

		if (!closed)
		{
			for (int i = 0; i < 5; ++i)
			{
				const float a = Pi / 2 * (float(i) / 5.0f);
				ring(path[0] - tangent(0) * (radius * std::cos(a)), tangent(0), std::max(radius * std::sin(a), 1e-4f), a - Pi / 2);
			}
		}

		for (int i = 0; i < count; ++i)
		{
			ring(path[i], tangent(i), radius, 0.0f);
		}

		if (closed)
		{
			// The frame comes back turned; join each vertex to the nearest one of the first ring.
			int best = 0;
			float nearest = 1e9f;

			for (int i = 0; i < sides; ++i)
			{
				const float d = glm::distance(Vertices[first + i].Position - path[0], Vertices[previous].Position - path[count - 1]);

				if (d < nearest)
				{
					nearest = d;
					best = i;
				}
			}

			for (int i = 0; i < sides; ++i)
			{
				const auto a = previous + static_cast<std::uint32_t>(i);
				const auto b = previous + static_cast<std::uint32_t>((i + 1) % sides);
				const auto c = first + static_cast<std::uint32_t>((i + best) % sides);
				const auto d = first + static_cast<std::uint32_t>((i + 1 + best) % sides);
				Indices.insert(Indices.end(), { a, b, d, a, d, c });
			}

			return;
		}

		for (int i = 1; i <= 5; ++i)
		{
			const float a = Pi / 2 * (float(i) / 5.0f);
			ring(path[count - 1] + tangent(count - 1) * (radius * std::sin(a)), tangent(count - 1), std::max(radius * std::cos(a), 1e-4f), a);
		}
	}

	void Mesh::Surface(int columns, int rows, const std::function<glm::vec3(float, float)>& at, std::uint32_t material)
	{
		const auto first = static_cast<std::uint32_t>(Vertices.size());
		std::vector<glm::vec3> points;
		points.reserve(std::size_t(columns + 1) * (rows + 1));

		for (int j = 0; j <= rows; ++j)
		{
			for (int i = 0; i <= columns; ++i)
			{
				points.push_back(at(float(i) / float(columns), float(j) / float(rows)));
			}
		}

		const auto point = [&](int i, int j) { return points[std::size_t(std::clamp(j, 0, rows)) * (columns + 1) + std::clamp(i, 0, columns)]; };

		for (int j = 0; j <= rows; ++j)
		{
			for (int i = 0; i <= columns; ++i)
			{
				const auto n = glm::normalize(glm::cross(point(i + 1, j) - point(i - 1, j), point(i, j + 1) - point(i, j - 1)));
				Vertices.push_back({ point(i, j), PackNormal(n, material) });
			}
		}

		for (int j = 0; j < rows; ++j)
		{
			for (int i = 0; i < columns; ++i)
			{
				const auto q = first + static_cast<std::uint32_t>(j * (columns + 1) + i);
				const auto up = q + static_cast<std::uint32_t>(columns + 1);
				Indices.insert(Indices.end(), { q, q + 1, up + 1, q, up + 1, up });
			}
		}
	}

	std::vector<glm::vec3> Rounded(std::span<const glm::vec3> corners, float radius, float step)
	{
		std::vector<glm::vec3> path;
		const auto line = [&](const glm::vec3& to)
		{
			if (path.empty())
			{
				path.push_back(to);
				return;
			}

			const auto from = path.back();
			const float length = glm::distance(from, to);
			const int count = std::max(1, static_cast<int>(std::ceil(length / step)));

			for (int i = 1; length > 1e-5f && i <= count; ++i)
			{
				path.push_back(glm::mix(from, to, float(i) / float(count)));
			}
		};
		const int count = static_cast<int>(corners.size());

		for (int i = 0; i < count; ++i)
		{
			if (i == 0 || i == count - 1)
			{
				line(corners[i]);
				continue;
			}

			const auto in = glm::normalize(corners[i] - corners[i - 1]);
			const auto out = glm::normalize(corners[i + 1] - corners[i]);
			const float turn = std::acos(std::clamp(glm::dot(in, out), -1.0f, 1.0f));

			if (turn < 0.02f)
			{
				line(corners[i]);
				continue;
			}

			// How far back from the corner the arc starts, within half of each side.
			const float room = 0.499f * std::min(glm::distance(corners[i], corners[i - 1]), glm::distance(corners[i + 1], corners[i]));
			const float back = std::min(radius * std::tan(turn * 0.5f), room);
			const float r = back / std::tan(turn * 0.5f);
			const auto start = corners[i] - in * back;
			const auto inward = glm::normalize(out - in * glm::dot(in, out));
			const auto center = start + inward * r;
			line(start);
			const int steps = std::max(2, static_cast<int>(std::ceil(turn * r / step * 1.5f)));

			for (int k = 1; k <= steps; ++k)
			{
				const float a = turn * float(k) / float(steps);
				path.push_back(center - inward * (r * std::cos(a)) + in * (r * std::sin(a)));
			}
		}

		return path;
	}

	std::vector<glm::vec3> Outline(std::span<const glm::vec3> path, float offset, const glm::vec3& normal, float step)
	{
		std::vector<glm::vec3> loop;
		const int count = static_cast<int>(path.size());
		const auto tangent = [&](int i) { return glm::normalize(path[std::min(i + 1, count - 1)] - path[std::max(i - 1, 0)]); };

		for (int i = 0; i < count; ++i)
		{
			loop.push_back(path[i] + glm::cross(normal, tangent(i)) * offset);
		}

		const int turns = std::max(6, static_cast<int>(Pi * offset / step * 1.5f));
		const auto cap = [&](int i, float side)
		{
			const auto along = tangent(i) * side;
			const auto left = glm::cross(normal, along);

			for (int k = 1; k < turns; ++k)
			{
				const float a = Pi * float(k) / float(turns);
				loop.push_back(path[i] + (left * std::cos(a) + along * std::sin(a)) * offset);
			}
		};
		cap(count - 1, 1.0f);

		for (int i = count - 1; i >= 0; --i)
		{
			loop.push_back(path[i] - glm::cross(normal, tangent(i)) * offset);
		}

		cap(0, -1.0f);
		return loop;
	}

	float Hash01(std::uint32_t x)
	{
		x ^= x >> 16;
		x *= 0x7feb352du;
		x ^= x >> 15;
		x *= 0x846ca68bu;
		x ^= x >> 16;
		return float(x) * 2.3283064e-10f;
	}

	float Noise(glm::vec3 p)
	{
		const auto base = glm::floor(p);
		const auto f = p - base;
		const auto u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
		float sum = 0.0f;

		for (int k = 0; k < 8; ++k)
		{
			const glm::ivec3 o(k & 1, (k >> 1) & 1, k >> 2);
			const auto c = glm::ivec3(base) + o;
			const float w = (o.x ? u.x : 1.0f - u.x) * (o.y ? u.y : 1.0f - u.y) * (o.z ? u.z : 1.0f - u.z);
			sum += w * Hash01(std::uint32_t(c.x) * 73856093u ^ std::uint32_t(c.y) * 19349663u ^ std::uint32_t(c.z) * 83492791u);
		}

		return sum;
	}

	float Fbm(glm::vec3 p, int octaves)
	{
		float sum = 0.0f;
		float weight = 0.5f;

		for (int i = 0; i < octaves; ++i)
		{
			sum += Noise(p) * weight;
			p = p * 2.03f + 17.31f;
			weight *= 0.5f;
		}

		return sum;
	}

} // namespace Cinema
