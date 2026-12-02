#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <span>
#include <vector>

namespace Engine
{

	// A half space: points with dot(Normal, p) <= Offset are inside.
	struct CutPlane
	{
		glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
		float Offset = 0.0f;

		float Distance(const glm::vec3& point) const { return glm::dot(Normal, point) - Offset; }
	};

	// A closed convex solid: its planes and the polygon each one contributes.
	struct ConvexSolid
	{
		struct Face
		{
			CutPlane Plane;
			std::vector<glm::vec3> Points;
		};

		std::vector<Face> Faces;

		bool Empty() const { return Faces.size() < 4; }

		// The distinct corners (what a convex hull collider is cooked from).
		std::vector<glm::vec3> Corners() const;

		float Volume() const;
	};

	ConvexSolid MakeBoxSolid(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation);

	// The part of `solid` inside the plane (empty when nothing with volume remains).
	ConvexSolid ClipSolid(const ConvexSolid& solid, const CutPlane& plane);

	// solid minus the convex volume bounded by `cutter`, appended as convex pieces that share
	// faces but never overlap: each cutter plane peels off what lies outside it, and what is
	// left inside all of them is the hole. False (pieces untouched) when they do not meet.
	// Slivers below `minimumVolume` are dropped.
	bool SubtractConvex(const ConvexSolid& solid, std::span<const CutPlane> cutter, std::vector<ConvexSolid>& pieces,
		float minimumVolume = 1.0e-5f);

} // namespace Engine
