#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>

namespace Engine
{

	// Authored rotations: degrees about X (pitch), Y (yaw) and Z (roll), applied roll first and
	// yaw last. Yaw covers the full circle and only pitch is limited to +-90, so turning
	// something about the world's up axis changes one number. (Transform::SetRotationEuler uses
	// glm's order instead, whose yaw stops at +-90.)
	inline glm::quat EulerToQuat(const glm::vec3& degrees)
	{
		const glm::vec3 radians = glm::radians(degrees);
		return glm::normalize(glm::angleAxis(radians.y, glm::vec3(0, 1, 0)) * glm::angleAxis(radians.x, glm::vec3(1, 0, 0)) *
			glm::angleAxis(radians.z, glm::vec3(0, 0, 1)));
	}

	inline glm::vec3 QuatToEuler(const glm::quat& rotation)
	{
		const glm::mat3 m = glm::mat3_cast(glm::normalize(rotation)); // m[column][row].
		const float sinPitch = glm::clamp(-m[2][1], -1.0f, 1.0f);
		glm::vec3 radians;
		radians.x = std::asin(sinPitch);

		if (std::abs(sinPitch) < 0.99999f)
		{
			radians.y = std::atan2(m[2][0], m[2][2]);
			radians.z = std::atan2(m[0][1], m[1][1]);
		}
		else
		{
			// Straight up or down: yaw and roll turn about the same axis; all of it is yaw.
			radians.y = std::atan2(-m[0][2], m[0][0]);
			radians.z = 0.0f;
		}

		return glm::degrees(radians);
	}

} // namespace Engine
