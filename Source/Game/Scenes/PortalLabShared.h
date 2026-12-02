#pragma once

#include <glm/glm.hpp>

namespace Game::PortalLabDetail
{

	inline constexpr glm::vec3 NearSpawn{ 0.0f, 0.0f, 25.0f };
	inline constexpr glm::vec3 FarSpawn{ 0.0f, 0.0f, -6.5f };

	// The gap between the two floors, and the hazard that fills all but the drop shaft.
	inline constexpr float GapMinZ = -4.0f;
	inline constexpr float GapMaxZ = 8.0f;
	inline constexpr float HazardMaxX = 6.0f;
	inline constexpr float HazardY = -5.0f;

	inline constexpr glm::vec3 PlatformHalf{ 1.5f, 0.25f, 1.5f };
	inline constexpr float PlatformX = -10.0f;
	inline constexpr glm::vec3 PlateCenter{ 0.0f, 0.0f, -14.0f };
	inline constexpr float PlateRadius = 1.1f;
	inline constexpr glm::vec3 DoorHalf{ 2.0f, 2.0f, 0.3f };
	inline constexpr glm::vec3 DoorClosed{ 0.0f, 2.0f, -23.0f };
	inline constexpr float DoorTravel = 3.9f;
	inline constexpr glm::vec3 BeaconCenter{ 6.0f, 1.4f, -27.0f };

} // namespace Game::PortalLabDetail
