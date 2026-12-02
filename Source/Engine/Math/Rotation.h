#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>

namespace Engine
{

	// The shortest turn from +Z to `direction` (any length but zero).
	inline glm::quat RotationFromZ(const glm::vec3& direction)
	{
		const glm::vec3 d = glm::normalize(direction);

		if (d.z < -0.9999f)
		{
			return glm::angleAxis(glm::radians(180.0f), glm::vec3(0, 1, 0));
		}

		return glm::normalize(glm::quat(1.0f + d.z, -d.y, d.x, 0.0f));
	}

	// Turns +Y to `direction`.
	inline glm::quat RotationFromY(const glm::vec3& direction)
	{
		return RotationFromZ(direction) * glm::angleAxis(glm::radians(90.0f), glm::vec3(1, 0, 0));
	}

	// The yaw, in degrees, that looks that way (0 is -Z, as for cameras).
	inline float YawOf(const glm::vec3& direction)
	{
		return glm::degrees(std::atan2(-direction.x, -direction.z));
	}

} // namespace Engine
