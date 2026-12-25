#include "Tools/Bake/Generators/FlickerCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>

namespace TakedownRush
{

	namespace
	{

		constexpr float Gap = 0.012f;	   // Closer than this the depth buffer cannot tell them apart from afar.
		constexpr float LeastArea = 0.35f; // Square metres.

		struct Flat
		{
			const FlickerFace* Face = nullptr;
			glm::vec3 Normal{};
			glm::vec3 Min{};
			glm::vec3 Max{};
			float Along = 0.0f; // Of the middle, along the normal its group shares.
		};

		// Area that two triangles in one plane share.
		float SharedArea(const Flat& a, const Flat& b, glm::vec3& at)
		{
			const glm::vec3 u = glm::normalize(a.Face->Points[1] - a.Face->Points[0]);
			const glm::vec3 v = glm::cross(a.Normal, u);
			const auto flat = [&](const glm::vec3& p) { return glm::vec2(glm::dot(p - a.Face->Points[0], u), glm::dot(p - a.Face->Points[0], v)); };
			std::vector<glm::vec2> shape{ flat(b.Face->Points[0]), flat(b.Face->Points[1]), flat(b.Face->Points[2]) };
			const glm::vec2 edge[3]{ flat(a.Face->Points[0]), flat(a.Face->Points[1]), flat(a.Face->Points[2]) };

			for (int e = 0; e < 3 && !shape.empty(); ++e)
			{
				const glm::vec2 from = edge[e];
				const glm::vec2 way = edge[(e + 1) % 3] - from;
				const auto side = [&](const glm::vec2& p) { return way.x * (p.y - from.y) - way.y * (p.x - from.x); };
				std::vector<glm::vec2> kept;

				for (std::size_t i = 0; i < shape.size(); ++i)
				{
					const glm::vec2 p = shape[i];
					const glm::vec2 q = shape[(i + 1) % shape.size()];
					const float sp = side(p);
					const float sq = side(q);

					if (sp >= 0.0f)
					{
						kept.push_back(p);
					}

					if ((sp > 0.0f && sq < 0.0f) || (sp < 0.0f && sq > 0.0f))
					{
						kept.push_back(p + (q - p) * (sp / (sp - sq)));
					}
				}

				shape = std::move(kept);
			}

			float area = 0.0f;
			glm::vec2 middle(0.0f);

			for (std::size_t i = 0; i < shape.size(); ++i)
			{
				const glm::vec2 p = shape[i];
				const glm::vec2 q = shape[(i + 1) % shape.size()];
				area += (p.x * q.y - p.y * q.x) * 0.5f;
				middle += p / static_cast<float>(shape.size());
			}

			at = a.Face->Points[0] + u * middle.x + v * middle.y;
			return area;
		}

	} // namespace

	void CheckFlicker(const std::vector<FlickerFace>& faces, const std::vector<std::string>& names, const std::function<bool(const glm::vec3&, float)>& shows, std::vector<std::string>& faults)
	{
		std::map<std::tuple<int, int, int>, std::vector<Flat>> groups; // By the way they face.

		for (const FlickerFace& face : faces)
		{
			const glm::vec3 cross = glm::cross(face.Points[1] - face.Points[0], face.Points[2] - face.Points[0]);
			const float twice = glm::length(cross);

			if (twice < LeastArea || cross.y < -0.6f * twice) // Nobody looks at it from below.
			{
				continue;
			}

			Flat flat;
			flat.Face = &face;
			flat.Normal = cross / twice;
			flat.Min = glm::min(face.Points[0], glm::min(face.Points[1], face.Points[2]));
			flat.Max = glm::max(face.Points[0], glm::max(face.Points[1], face.Points[2]));
			const glm::ivec3 key(glm::round(flat.Normal * 50.0f + 0.137f));
			flat.Along = glm::dot(glm::normalize(glm::vec3(key) - 0.137f), (face.Points[0] + face.Points[1] + face.Points[2]) / 3.0f);
			groups[{ key.x, key.y, key.z }].push_back(flat);
		}

		// Something right behind the face's back does not count, but right in front of it does: two boxes
		// end to end hide the ends of both.
		const auto hidden = [&](const Flat& a, const glm::vec3& at)
		{
			const glm::ivec3 key(glm::round(-a.Normal * 50.0f + 0.137f));

			for (int dx = -1; dx <= 1; ++dx)
			{
				for (int dy = -1; dy <= 1; ++dy)
				{
					for (int dz = -1; dz <= 1; ++dz)
					{
						const auto found = groups.find({ key.x + dx, key.y + dy, key.z + dz });

						if (found == groups.end())
						{
							continue;
						}

						for (const Flat& c : found->second)
						{
							if (glm::any(glm::lessThan(c.Max + 0.1f, at)) || glm::any(glm::greaterThan(c.Min - 0.1f, at)) || std::abs(glm::dot(c.Normal, at - c.Face->Points[0])) > 0.09f)
							{
								continue;
							}

							bool in = true;

							for (int e = 0; e < 3 && in; ++e)
							{
								in = glm::dot(glm::cross(c.Face->Points[(e + 1) % 3] - c.Face->Points[e], at - c.Face->Points[e]), c.Normal) > -0.02f;
							}

							if (in)
							{
								return true;
							}
						}
					}
				}
			}

			return false;
		};

		struct Spot
		{
			float Area = 0.0f;
			glm::vec3 At{};
		};

		std::map<std::tuple<int, int, int, int, int, int>, Spot> spots;

		for (auto& [way, group] : groups)
		{
			std::sort(group.begin(), group.end(), [](const Flat& a, const Flat& b) { return a.Along < b.Along; });

			for (std::size_t i = 0; i < group.size(); ++i)
			{
				const Flat& a = group[i];

				for (std::size_t k = i + 1; k < group.size() && group[k].Along - a.Along < 0.6f; ++k)
				{
					const Flat& b = group[k];

					if ((a.Face->Shape == b.Face->Shape && a.Face->Colour == b.Face->Colour) || glm::any(glm::lessThan(a.Max + Gap, b.Min)) || glm::any(glm::lessThan(b.Max + Gap, a.Min)) ||
						glm::dot(a.Normal, b.Normal) < 0.9995f)
					{
						continue;
					}

					glm::vec3 at{};

					if (const float area = SharedArea(a, b, at); area > 0.02f && std::abs(glm::dot(a.Normal, at - b.Face->Points[0])) < Gap && !hidden(a, at))
					{
						const glm::ivec3 place(glm::floor(at / 12.0f));
						Spot& spot = spots[{ a.Face->Shape, b.Face->Shape, std::min(a.Face->Colour, b.Face->Colour), std::max(a.Face->Colour, b.Face->Colour), place.x, place.z }];
						spot.Area += area;
						spot.At = at;
					}
				}
			}
		}

		for (const auto& [who, spot] : spots)
		{
			// Two faces of one flat colour in one plane look like one.
			if (spot.Area >= LeastArea && (std::get<2>(who) != std::get<3>(who) || std::get<2>(who) < 0) && shows(spot.At, spot.Area))
			{
				char text[256];
				std::snprintf(text, sizeof(text), "%s and %s flicker over each other at %.1f, %.1f, %.1f (%.1f m2, colours %d and %d)", names[static_cast<std::size_t>(std::get<0>(who))].c_str(),
					names[static_cast<std::size_t>(std::get<1>(who))].c_str(), spot.At.x, spot.At.y, spot.At.z, spot.Area, std::get<2>(who), std::get<3>(who));
				faults.push_back(text);
			}
		}
	}

} // namespace TakedownRush
