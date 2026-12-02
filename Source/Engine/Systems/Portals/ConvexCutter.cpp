#include "Engine/Systems/Portals/ConvexCutter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace Engine
{

	namespace
	{

		constexpr float PlaneEpsilon = 1.0e-4f;
		constexpr float WeldDistance = 2.0e-4f;

		void AddUnique(std::vector<glm::vec3>& points, const glm::vec3& point)
		{
			for (const auto& existing : points)
			{
				const glm::vec3 d = existing - point;

				if (glm::dot(d, d) < WeldDistance * WeldDistance)
				{
					return;
				}
			}

			points.push_back(point);
		}

		// Counter-clockwise around the normal. The points lie on one convex polygon.
		void SortAround(std::vector<glm::vec3>& points, const glm::vec3& normal)
		{
			glm::vec3 center(0.0f);

			for (const auto& point : points)
			{
				center += point;
			}

			center /= float(points.size());
			const glm::vec3 helper = std::abs(normal.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
			const glm::vec3 tangent = glm::normalize(glm::cross(helper, normal));
			const glm::vec3 bitangent = glm::cross(normal, tangent);
			const auto angle = [&](const glm::vec3& p)
			{
				return std::atan2(glm::dot(p - center, bitangent), glm::dot(p - center, tangent));
			};
			std::sort(points.begin(), points.end(),
				[&](const glm::vec3& a, const glm::vec3& b)
				{
					return angle(a) < angle(b);
				});
		}

	} // namespace

	std::vector<glm::vec3> ConvexSolid::Corners() const
	{
		std::vector<glm::vec3> corners;

		for (const auto& face : Faces)
		{
			for (const auto& point : face.Points)
			{
				AddUnique(corners, point);
			}
		}

		return corners;
	}

	float ConvexSolid::Volume() const
	{
		if (Empty())
		{
			return 0.0f;
		}

		const glm::vec3 apex = Faces[0].Points[0];
		float volume = 0.0f;

		for (const auto& face : Faces)
		{
			for (std::size_t i = 2; i < face.Points.size(); ++i)
			{
				volume += glm::dot(face.Points[0] - apex, glm::cross(face.Points[i - 1] - apex, face.Points[i] - apex));
			}
		}

		return std::abs(volume) / 6.0f;
	}

	ConvexSolid MakeBoxSolid(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation)
	{
		static constexpr std::array<std::array<float, 2>, 4> Corners{ { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } } };
		ConvexSolid solid;

		for (int axis = 0; axis < 3; ++axis)
		{
			for (float side : { -1.0f, 1.0f })
			{
				glm::vec3 normal(0.0f);
				normal[axis] = side;
				ConvexSolid::Face face;
				face.Plane.Normal = rotation * normal;
				const int u = (axis + 1) % 3;
				const int v = (axis + 2) % 3;

				for (const auto& corner : Corners)
				{
					glm::vec3 local = normal * halfExtents;
					local[u] = corner[0] * halfExtents[u];
					local[v] = corner[1] * halfExtents[v];
					face.Points.push_back(center + rotation * local);
				}

				face.Plane.Offset = glm::dot(face.Plane.Normal, face.Points[0]);
				SortAround(face.Points, face.Plane.Normal);
				solid.Faces.push_back(std::move(face));
			}
		}

		return solid;
	}

	ConvexSolid ClipSolid(const ConvexSolid& solid, const CutPlane& plane)
	{
		float lowest = 0.0f;
		float highest = 0.0f;

		for (const auto& face : solid.Faces)
		{
			for (const auto& point : face.Points)
			{
				const float distance = plane.Distance(point);
				lowest = std::min(lowest, distance);
				highest = std::max(highest, distance);
			}
		}

		if (highest <= PlaneEpsilon)
		{
			return solid;
		}

		if (lowest >= -PlaneEpsilon)
		{
			return {};
		}

		ConvexSolid result;
		ConvexSolid::Face cap;
		cap.Plane = plane;

		for (const auto& face : solid.Faces)
		{
			ConvexSolid::Face clipped;
			clipped.Plane = face.Plane;

			for (std::size_t i = 0; i < face.Points.size(); ++i)
			{
				const glm::vec3& a = face.Points[i];
				const glm::vec3& b = face.Points[(i + 1) % face.Points.size()];
				const float da = plane.Distance(a);
				const float db = plane.Distance(b);

				if (da <= PlaneEpsilon)
				{
					AddUnique(clipped.Points, a);

					if (da >= -PlaneEpsilon)
					{
						AddUnique(cap.Points, a);
					}
				}

				if ((da < -PlaneEpsilon && db > PlaneEpsilon) || (da > PlaneEpsilon && db < -PlaneEpsilon))
				{
					const glm::vec3 crossing = a + (b - a) * (da / (da - db));
					AddUnique(clipped.Points, crossing);
					AddUnique(cap.Points, crossing);
				}
			}

			if (clipped.Points.size() >= 3)
			{
				result.Faces.push_back(std::move(clipped));
			}
		}

		if (cap.Points.size() >= 3)
		{
			SortAround(cap.Points, plane.Normal);
			result.Faces.push_back(std::move(cap));
		}

		return result.Empty() ? ConvexSolid{} : result;
	}

	bool SubtractConvex(
		const ConvexSolid& solid, std::span<const CutPlane> cutter, std::vector<ConvexSolid>& pieces, float minimumVolume)
	{
		std::vector<ConvexSolid> outside;
		ConvexSolid inside = solid;

		for (const auto& plane : cutter)
		{
			ConvexSolid piece = ClipSolid(inside, { -plane.Normal, -plane.Offset });

			if (piece.Volume() > minimumVolume)
			{
				outside.push_back(std::move(piece));
			}

			inside = ClipSolid(inside, plane);

			if (inside.Empty())
			{
				return false;
			}
		}

		if (inside.Volume() <= minimumVolume)
		{
			return false;
		}

		std::move(outside.begin(), outside.end(), std::back_inserter(pieces));
		return true;
	}

} // namespace Engine
