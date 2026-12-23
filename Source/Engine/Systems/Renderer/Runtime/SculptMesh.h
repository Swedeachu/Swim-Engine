#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <vector>

// Modelling by sculpting: shapes that melt into each other (a fin into a flank, a brow over an
// eye), are carved out of each other (a mouth, a gill), and are then skinned with an even,
// smoothly shaded mesh. For anything grown rather than built: animals, rocks, bodywork. Things
// made of flat plates and turned parts are better lofted.
namespace Engine::Sculpt
{

	// A solid: the distance to its surface, below zero inside. It need only be roughly the true
	// distance, but never more than it by much. Min and Max hold all of it.
	struct Shape
	{
		std::function<float(const glm::vec3&)> Distance;
		glm::vec3 Min{ 0.0f };
		glm::vec3 Max{ 0.0f };
	};

	Shape Ellipsoid(const glm::vec3& centre, const glm::vec3& radii);

	// From a (ra thick) to b (rb thick), round at both ends.
	Shape Limb(const glm::vec3& a, const glm::vec3& b, float ra, float rb);

	Shape RoundBox(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& turn, float round);

	// A station of a body that runs along Z.
	struct Rib
	{
		float Z = 0.0f;
		float HalfWidth = 0.0f;
		float Top = 0.0f; // Height of its back and of its belly.
		float Bottom = 0.0f;
	};

	// Smooth through all of its ribs (at least two, by rising Z). `square`: 2 an ellipse, more a
	// fuller section.
	Shape Body(std::vector<Rib> ribs, float square = 2.0f);

	// A fin or a wing: from its root edge (front, back) to its tip (front, back), `thick` at the
	// root, thinning to the tip and to both edges; `sweep` bows the edges backwards.
	Shape Fin(const glm::vec3& rootFront, const glm::vec3& rootBack, const glm::vec3& tipFront, const glm::vec3& tipBack, float thick, float sweep = 0.0f);

	// Together, melted into each other over about `soft` metres.
	Shape Blend(Shape a, Shape b, float soft);

	// `b` taken out of `a`, its rim rounded by `soft`.
	Shape Carve(Shape a, Shape b, float soft);

	// The same on both sides of x = 0 (model the +X side).
	Shape Mirrored(Shape shape);

	struct Skin
	{
		std::vector<glm::vec3> Positions;
		std::vector<glm::vec3> Normals;
		std::vector<std::uint32_t> Quads; // Four each, counter-clockwise from outside.
	};

	// `cell`: about how large a face is.
	Skin MakeSkin(const Shape& shape, float cell);

} // namespace Engine::Sculpt
