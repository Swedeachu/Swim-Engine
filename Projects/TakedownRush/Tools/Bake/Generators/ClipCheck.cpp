#include "Tools/Bake/Generators/ClipCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_map>

namespace TakedownRush
{

	namespace
	{

		constexpr float CellSize = 16.0f;

		std::int64_t Key(int x, int z) { return (static_cast<std::int64_t>(x) << 32) ^ static_cast<std::uint32_t>(z); }

		// Does the line a-b go through the triangle? Touching at an end does not count.
		bool Through(const glm::vec3& a, const glm::vec3& b, const glm::vec3* t)
		{
			const glm::vec3 d = b - a;
			const glm::vec3 e1 = t[1] - t[0];
			const glm::vec3 e2 = t[2] - t[0];
			const glm::vec3 h = glm::cross(d, e2);
			const float det = glm::dot(e1, h);

			if (std::abs(det) < 1e-6f)
			{
				return false;
			}

			const glm::vec3 s = a - t[0];
			const float u = glm::dot(s, h) / det;
			const glm::vec3 q = glm::cross(s, e1);
			const float v = glm::dot(d, q) / det;
			const float along = glm::dot(e2, q) / det;
			return u >= 0.0f && v >= 0.0f && u + v <= 1.0f && along > 0.02f && along < 0.98f;
		}

		bool Cross(const glm::vec3* a, const glm::vec3* b)
		{
			for (int k = 0; k < 3; ++k)
			{
				if (Through(a[k], a[(k + 1) % 3], b) || Through(b[k], b[(k + 1) % 3], a))
				{
					return true;
				}
			}

			return false;
		}

	} // namespace

	void CheckClipping(const std::vector<ClipShape>& signs, const std::vector<ClipShape>& solids, const std::function<float(float x, float z)>& ground,
		std::vector<std::string>& faults)
	{
		struct Ref
		{
			const ClipShape* Shape;
			std::size_t First;
		};
		std::unordered_map<std::int64_t, std::vector<Ref>> cells;
		const auto reach = [](const glm::vec3* t, auto&& visit)
		{
			const glm::vec3 lo = glm::min(glm::min(t[0], t[1]), t[2]) / CellSize;
			const glm::vec3 hi = glm::max(glm::max(t[0], t[1]), t[2]) / CellSize;

			for (int z = static_cast<int>(std::floor(lo.z)); z <= static_cast<int>(std::floor(hi.z)); ++z)
			{
				for (int x = static_cast<int>(std::floor(lo.x)); x <= static_cast<int>(std::floor(hi.x)); ++x)
				{
					visit(Key(x, z));
				}
			}
		};

		for (const ClipShape& solid : solids)
		{
			for (std::size_t i = 0; i + 2 < solid.Points.size(); i += 3)
			{
				reach(&solid.Points[i], [&](std::int64_t key) { cells[key].push_back({ &solid, i }); });
			}
		}

		std::vector<glm::vec3> told; // One report a place.

		for (const ClipShape& sign : signs)
		{
			for (std::size_t i = 0; i + 2 < sign.Points.size(); i += 3)
			{
				const glm::vec3* t = &sign.Points[i];
				const glm::vec3 middle = (t[0] + t[1] + t[2]) / 3.0f;

				if (std::any_of(told.begin(), told.end(), [&](const glm::vec3& at) { return glm::distance(at, middle) < 9.0f; }))
				{
					continue;
				}

				std::string by;

				for (int a = 0; a <= 4 && by.empty(); ++a)
				{
					for (int b = 0; b <= 4 - a && by.empty(); ++b)
					{
						const glm::vec3 p = t[0] + (t[1] - t[0]) * (static_cast<float>(a) / 4.0f) + (t[2] - t[0]) * (static_cast<float>(b) / 4.0f);
						by = ground(p.x, p.z) > p.y + 0.05f ? "the ground" : "";
					}
				}

				reach(t,
					[&](std::int64_t key)
					{
						const auto found = cells.find(key);

						if (!by.empty() || found == cells.end())
						{
							return;
						}

						for (const Ref& ref : found->second)
						{
							if (Cross(t, &ref.Shape->Points[ref.First]))
							{
								by = ref.Shape->Name;
								return;
							}
						}
					});

				if (!by.empty())
				{
					char where[96];
					std::snprintf(where, sizeof(where), " at %.0f, %.0f, %.0f", middle.x, middle.y, middle.z);
					faults.push_back(sign.Name + " is cut into by " + by + where);
					told.push_back(middle);
				}
			}
		}
	}

} // namespace TakedownRush
