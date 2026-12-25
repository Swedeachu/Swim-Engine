#include "Tools/Bake/Generators/LooseCheck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <tuple>
#include <unordered_map>

namespace TakedownRush
{

	namespace
	{

		using Triangle = std::array<glm::vec3, 3>;

		struct Groups
		{
			std::vector<int> Parent;

			explicit Groups(std::size_t count) : Parent(count) { std::iota(Parent.begin(), Parent.end(), 0); }

			int Find(int i)
			{
				while (Parent[static_cast<std::size_t>(i)] != i)
				{
					i = Parent[static_cast<std::size_t>(i)] = Parent[static_cast<std::size_t>(Parent[static_cast<std::size_t>(i)])];
				}

				return i;
			}

			void Join(int a, int b) { Parent[static_cast<std::size_t>(Find(a))] = Find(b); }
		};

		float ToSegment(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b)
		{
			const glm::vec3 d = b - a;
			const float t = std::clamp(glm::dot(p - a, d) / std::max(glm::dot(d, d), 1e-12f), 0.0f, 1.0f);
			return glm::length(a + d * t - p);
		}

		float ToTriangle(const glm::vec3& p, const Triangle& t)
		{
			const glm::vec3 n = glm::cross(t[1] - t[0], t[2] - t[0]);
			const float area = glm::length(n);
			bool inside = area > 1e-10f;

			for (std::size_t e = 0; e < 3 && inside; ++e)
			{
				inside = glm::dot(glm::cross(t[(e + 1) % 3] - t[e], p - t[e]), n) >= 0.0f;
			}

			return inside ? std::abs(glm::dot(p - t[0], n)) / area : std::min({ ToSegment(p, t[0], t[1]), ToSegment(p, t[1], t[2]), ToSegment(p, t[2], t[0]) });
		}

		float BetweenSegments(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d)
		{
			const glm::vec3 u = b - a;
			const glm::vec3 v = d - c;
			const glm::vec3 w = a - c;
			const float uu = glm::dot(u, u);
			const float uv = glm::dot(u, v);
			const float vv = glm::dot(v, v);
			const float det = uu * vv - uv * uv;
			const float s = det > 1e-12f ? std::clamp((uv * glm::dot(v, w) - vv * glm::dot(u, w)) / det, 0.0f, 1.0f) : 0.0f;
			return ToSegment(a + u * s, c, d);
		}

		bool Crosses(const glm::vec3& a, const glm::vec3& b, const Triangle& t)
		{
			const glm::vec3 n = glm::cross(t[1] - t[0], t[2] - t[0]);
			const float da = glm::dot(a - t[0], n);
			const float db = glm::dot(b - t[0], n);

			if ((da > 0.0f) == (db > 0.0f) || da == db)
			{
				return false;
			}

			return ToTriangle(glm::mix(a, b, da / (da - db)), t) < 1e-4f;
		}

		bool Near(const Triangle& a, const Triangle& b, float gap)
		{
			for (std::size_t i = 0; i < 3; ++i)
			{
				if (ToTriangle(a[i], b) < gap || ToTriangle(b[i], a) < gap || Crosses(a[i], a[(i + 1) % 3], b) || Crosses(b[i], b[(i + 1) % 3], a))
				{
					return true;
				}

				for (std::size_t k = 0; k < 3; ++k)
				{
					if (BetweenSegments(a[i], a[(i + 1) % 3], b[k], b[(k + 1) % 3]) < gap)
					{
						return true;
					}
				}
			}

			return false;
		}

	} // namespace

	void LooseShape::Add(const FlatMesh& mesh)
	{
		const auto& corners = mesh.Vertices();

		for (std::size_t i = 0; i + 2 < corners.size(); i += 3)
		{
			Points.insert(Points.end(), { corners[i].Position, corners[i + 1].Position, corners[i + 2].Position });
			Tags.push_back(corners[i].Swatch);
		}
	}

	void LooseShape::Add(const UvMesh& mesh, int tag)
	{
		const auto data = mesh.ToMeshData();

		for (std::size_t i = 0; i + 2 < data.Indices.size(); i += 3)
		{
			for (std::size_t k = 0; k < 3; ++k)
			{
				const auto& p = data.Vertices[data.Indices[i + k]].Position;
				Points.emplace_back(p[0], p[1], p[2]);
			}

			Tags.push_back(tag);
		}
	}

	std::vector<LoosePart> FindLooseParts(const LooseShape& shape, float gap, const std::function<bool(const glm::vec3&)>& stands)
	{
		const std::size_t count = shape.Points.size() / 3;
		Groups groups(count + 1); // The last is the ground.
		const int standing = static_cast<int>(count);
		std::map<std::tuple<int, int, int>, int> corners;
		glm::vec3 low(1e30f);
		glm::vec3 high(-1e30f);

		for (std::size_t i = 0; i < shape.Points.size(); ++i)
		{
			const glm::vec3& p = shape.Points[i];
			const glm::ivec3 q(glm::round(p * 1000.0f));
			groups.Join(static_cast<int>(i / 3), corners.try_emplace({ q.x, q.y, q.z }, static_cast<int>(i / 3)).first->second);
			low = glm::min(low, p);
			high = glm::max(high, p);

			if (stands && stands(p))
			{
				groups.Join(static_cast<int>(i / 3), standing);
			}
		}

		// What shares a cell of a grid may touch.
		const float cell = std::clamp(glm::length(high - low) / 60.0f, 0.12f, 4.0f);
		std::unordered_map<std::uint64_t, std::vector<int>> grid;
		const auto triangle = [&](int i) { const std::size_t at = static_cast<std::size_t>(i) * 3; return Triangle{ shape.Points[at], shape.Points[at + 1], shape.Points[at + 2] }; };

		for (int i = 0; i < standing; ++i)
		{
			const Triangle t = triangle(i);
			const glm::ivec3 a(glm::floor((glm::min(glm::min(t[0], t[1]), t[2]) - low - gap) / cell));
			const glm::ivec3 b(glm::floor((glm::max(glm::max(t[0], t[1]), t[2]) - low + gap) / cell));

			for (int x = a.x; x <= b.x; ++x)
			{
				for (int y = a.y; y <= b.y; ++y)
				{
					for (int z = a.z; z <= b.z; ++z)
					{
						grid[(static_cast<std::uint64_t>(x + 8) << 40) ^ (static_cast<std::uint64_t>(y + 8) << 20) ^ static_cast<std::uint64_t>(z + 8)].push_back(i);
					}
				}
			}
		}

		for (const auto& [where, list] : grid)
		{
			for (std::size_t x = 1; x < list.size(); ++x)
			{
				const Triangle a = triangle(list[x]);
				const glm::vec3 min = glm::min(glm::min(a[0], a[1]), a[2]) - gap;
				const glm::vec3 max = glm::max(glm::max(a[0], a[1]), a[2]) + gap;

				for (std::size_t y = 0; y < x; ++y)
				{
					if (groups.Find(list[x]) == groups.Find(list[y]))
					{
						continue;
					}

					const Triangle b = triangle(list[y]);

					if (glm::any(glm::greaterThan(min, glm::max(glm::max(b[0], b[1]), b[2]))) || glm::any(glm::greaterThan(glm::min(glm::min(b[0], b[1]), b[2]), max)))
					{
						continue;
					}

					if (Near(a, b, gap))
					{
						groups.Join(list[x], list[y]);
					}
				}
			}
		}

		std::map<int, LoosePart> parts;
		std::map<int, float> sizes;

		for (int i = 0; i < standing; ++i)
		{
			const Triangle t = triangle(i);
			const int group = groups.Find(i);
			LoosePart& part = parts.try_emplace(group, LoosePart{ t[0], t[0], shape.Tags[static_cast<std::size_t>(i)] }).first->second;
			part.Min = glm::min(part.Min, glm::min(glm::min(t[0], t[1]), t[2]));
			part.Max = glm::max(part.Max, glm::max(glm::max(t[0], t[1]), t[2]));
			sizes[group] += glm::length(glm::cross(t[1] - t[0], t[2] - t[0]));
		}

		int main = groups.Find(standing);

		if (!stands && !sizes.empty())
		{
			main = std::max_element(sizes.begin(), sizes.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
		}

		std::vector<LoosePart> loose;

		for (const auto& [group, part] : parts)
		{
			if (group != main)
			{
				loose.push_back(part);
			}
		}

		return loose;
	}

} // namespace TakedownRush
