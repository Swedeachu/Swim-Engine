#pragma once

#include <glm/glm.hpp>

#include <algorithm>

namespace Engine
{

	// A damped spring, pulled to zero: add to its velocity and it swings back. For recoil, sway
	// and shaken views.
	struct Spring
	{
		glm::vec3 Value{ 0.0f };
		glm::vec3 Velocity{ 0.0f };

		void Update(float dt, float stiffness, float damping)
		{
			// Small steps stay stable at any frame rate.
			for (float left = std::min(dt, 0.1f); left > 0.0f; left -= 0.004f)
			{
				const float step = std::min(left, 0.004f);
				Velocity += (Value * -stiffness - Velocity * damping) * step;
				Value += Velocity * step;
			}
		}
	};

} // namespace Engine
