#pragma once

#include <glm/glm.hpp>

#include <functional>
#include <string>
#include <vector>

// Finds walls and props of a course that lie in one plane and overlap: they flicker as the camera
// moves (z-fighting). For the audit, not for playing.
namespace TakedownRush
{

	struct FlickerFace
	{
		glm::vec3 Points[3]{};
		int Shape = 0;	// Index into the names.
		int Colour = 0; // Faces of one shape and colour may lie over each other: nobody sees that.
	};

	// `shows` says whether that many square metres there can be made out from where anybody drives.
	void CheckFlicker(const std::vector<FlickerFace>& faces, const std::vector<std::string>& names, const std::function<bool(const glm::vec3&, float)>& shows, std::vector<std::string>& faults);

} // namespace TakedownRush
