#pragma once

#include "Racing/Making.h"

#include <glm/glm.hpp>

#include <functional>
#include <vector>

namespace TakedownRush
{

	// A part of a model that hangs in the air: nothing else of it comes near.
	struct LoosePart
	{
		glm::vec3 Min{ 0.0f };
		glm::vec3 Max{ 0.0f };
		int Tag = 0; // Of its first triangle.
	};

	// The corners of a model's triangles, and one tag (a colour, say) to a triangle.
	struct LooseShape
	{
		std::vector<glm::vec3> Points;
		std::vector<int> Tags;

		void Add(const FlatMesh& mesh);
		void Add(const UvMesh& mesh, int tag);
	};

	// Every part that is not joined to the rest, `gap` metres apart still being joined. `stands`: whether
	// a corner there is on the ground; without it the largest part is what the others hang on.
	std::vector<LoosePart> FindLooseParts(const LooseShape& shape, float gap = 0.012f, const std::function<bool(const glm::vec3&)>& stands = {});

} // namespace TakedownRush
