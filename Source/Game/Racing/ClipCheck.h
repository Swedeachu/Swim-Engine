#pragma once

#include <glm/glm.hpp>

#include <functional>
#include <string>
#include <vector>

namespace Game::Racing
{

	// Flat pieces that must be seen whole (hoardings, screens, arrow walls), as triangles, and the
	// solid things of the scene (buildings, rock) in the same form.
	struct ClipShape
	{
		std::string Name;
		std::vector<glm::vec3> Points; // Three to a triangle.
	};

	// Reports every sign the ground comes up through, or that a building or a rock cuts into.
	// `ground` is the height of the land.
	void CheckClipping(const std::vector<ClipShape>& signs, const std::vector<ClipShape>& solids, const std::function<float(float x, float z)>& ground,
		std::vector<std::string>& faults);

} // namespace Game::Racing
