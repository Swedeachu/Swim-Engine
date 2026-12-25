#pragma once

#include "Chambers/Arena.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace Portals::PortalEndlessDetail
{

	// --- How chambers are laid out ---

	inline constexpr float DoorHalf = 2.0f;
	inline constexpr float DoorHeight = 4.0f;
	inline constexpr float DoorPassable = 0.6f; // Open this far, it blocks nothing: not in the wall either, where a rift may lead.
	inline constexpr float CorridorWall = 0.5f;

	// The frame around a door. One side has room for every signal's trail, and above it are
	// the lamps they go to. A cell with a door is at least 5 m high.
	inline constexpr float FrameInside = 1.05f;
	inline constexpr float FrameOutside = DoorHalf + 0.25f;
	inline constexpr float FrameHeight = 3.4f;
	inline constexpr float FrameTop = 4.95f;
	inline constexpr float FrameOut = 0.08f; // Of the wall.
	inline constexpr float SignHeight = 4.5f;
	inline constexpr float FieldDepth = 3.0f; // Into the way out.
	inline constexpr float Margin = 6.0f;	  // Around a chamber's cells, for what is behind its walls.
	inline constexpr float BridgeLevel = -0.15f;

	// What a biome looks like.
	struct BiomeLook
	{
		glm::vec3 Lamp{ 0.9f, 0.96f, 1.0f };
		float Light = 1.0f;
		glm::vec3 Accent{ 0.45f, 0.75f, 1.0f };
		glm::vec3 Ambient{ 0.22f, 0.23f, 0.245f };
		glm::vec3 White{ 0.85f, 0.865f, 0.875f };
		glm::vec3 Dark{ 0.02f, 0.022f, 0.026f };
		glm::vec3 Motes{ 0.7f, 0.85f, 1.0f };
		float Rise = 0.05f; // How fast those go up.
	};

	inline const BiomeLook& LookOf(Arena::Biome biome)
	{
		static const std::array<BiomeLook, std::size_t(Arena::Biome::Count)> looks{ {
			// Clinic, night shift, overgrown, foundry.
			{},
			{ { 1.0f, 0.72f, 0.4f }, 0.6f, { 0.2f, 0.45f, 1.0f }, { 0.07f, 0.09f, 0.16f }, { 0.66f, 0.7f, 0.78f },
				{ 0.014f, 0.017f, 0.026f }, { 0.35f, 0.55f, 1.0f }, 0.03f },
			{ { 1.0f, 0.95f, 0.72f }, 1.05f, { 0.45f, 1.0f, 0.4f }, { 0.17f, 0.24f, 0.15f }, { 0.78f, 0.82f, 0.7f },
				{ 0.019f, 0.027f, 0.018f }, { 0.8f, 1.0f, 0.4f }, 0.1f },
			{ { 1.0f, 0.6f, 0.3f }, 0.95f, { 1.0f, 0.35f, 0.08f }, { 0.2f, 0.13f, 0.09f }, { 0.8f, 0.74f, 0.67f },
				{ 0.028f, 0.021f, 0.017f }, { 1.0f, 0.45f, 0.12f }, 0.7f },
			// Reactor, cryo, archive, dusk.
			{ { 0.7f, 1.0f, 0.92f }, 0.8f, { 0.1f, 1.0f, 0.75f }, { 0.08f, 0.19f, 0.17f }, { 0.74f, 0.82f, 0.8f },
				{ 0.013f, 0.024f, 0.023f }, { 0.2f, 1.0f, 0.75f }, 0.4f },
			{ { 0.75f, 0.92f, 1.0f }, 1.1f, { 0.5f, 0.9f, 1.0f }, { 0.22f, 0.29f, 0.36f }, { 0.82f, 0.9f, 0.96f },
				{ 0.021f, 0.029f, 0.037f }, { 0.9f, 0.97f, 1.0f }, -0.45f },
			{ { 1.0f, 0.82f, 0.58f }, 0.85f, { 1.0f, 0.75f, 0.3f }, { 0.2f, 0.16f, 0.12f }, { 0.86f, 0.81f, 0.72f },
				{ 0.03f, 0.02f, 0.014f }, { 1.0f, 0.85f, 0.6f }, 0.02f },
			{ { 1.0f, 0.66f, 0.5f }, 1.1f, { 1.0f, 0.3f, 0.65f }, { 0.23f, 0.18f, 0.22f }, { 0.84f, 0.78f, 0.78f },
				{ 0.022f, 0.018f, 0.023f }, { 1.0f, 0.6f, 0.75f }, 0.06f },
		} };
		return looks[std::size_t(biome)];
	}

	// Gel falls from here, and comes out of a rift on a wall at about 12.5 m/s.
	inline constexpr float NozzleHeight = 8.0f;

	// Trails run beside the walls, each signal's a little further out.
	inline constexpr float TrailLane = 0.6f;
	inline constexpr float TrailGap = 0.2f;
	inline constexpr float TrailHalf = 0.065f;
	inline constexpr float SignStep = 0.56f; // Between a door's lamps.

	// --- Devices ---

	inline constexpr float ButtonHeight = 1.0f;
	inline constexpr float PlateHalf = 0.95f;
	inline constexpr float DispenserHeight = 4.2f;
	inline constexpr float TubeRadius = 0.78f;
	inline constexpr float TubeLength = 1.5f;
	inline constexpr float CubeSize = 0.8f;
	inline constexpr float CubeMass = 30.0f;
	inline constexpr float SentryMass = 15.0f; // Too light for a plate.
	inline constexpr glm::vec3 SentrySize{ 0.55f, 1.5f, 0.55f }; // Rays out of a rift at the foot of a wall hit it.
	inline constexpr glm::vec3 PlatformHalf{ 1.9f, 0.15f, 1.9f };
	inline constexpr float WalkHalf = 1.5f;
	inline constexpr float SlabLength = 2.0f; // Of a walkway, from one to the next.
	inline constexpr float SlabHalfHeight = 0.1f;
	inline constexpr float SlabGap = 0.05f;
	inline constexpr float BridgeWidth = 1.8f;
	inline constexpr float StreamRadius = 1.1f;
	inline constexpr float BasketHalf = 1.35f;
	inline constexpr float BasketHeight = 0.9f;
	inline constexpr float PadHalf = 1.2f;
	inline constexpr float UpdraftRadius = 1.5f;
	inline constexpr float CubeRest = 0.5f; // In its tube, above the blades.
	inline constexpr float BladeLength = 0.68f;
	inline constexpr glm::vec3 BridgeColor{ 1.0f, 0.82f, 0.4f };
	inline constexpr glm::vec3 StreamColor{ 1.0f, 0.42f, 0.28f };
	inline constexpr glm::vec3 RayColor{ 0.2f, 0.75f, 1.0f };
	inline constexpr glm::vec3 FieldColor{ 0.55f, 0.45f, 1.0f };
	inline constexpr glm::vec3 VentColor{ 0.7f, 1.0f, 0.35f };
	inline constexpr glm::vec3 LampColor{ 0.9f, 0.96f, 1.0f };
	inline constexpr glm::vec3 SentryColor{ 1.0f, 0.55f, 0.08f };
	inline constexpr glm::vec3 CubeColor{ 0.9f, 0.52f, 0.12f };

	// How far along a ray comes closest to an upright line, and how close.
	inline std::pair<float, float> FindClosest(
		const glm::vec3& from, const glm::vec3& along, float length, const glm::vec3& center, float halfHeight)
	{
		const glm::vec3 up(0.0f, 1.0f, 0.0f);
		const glm::vec3 offset = from - center;
		const float b = along.y;
		const float d = glm::dot(along, offset);
		const float e = offset.y;
		const float denominator = 1.0f - b * b;
		float t = denominator > 1.0e-4f ? (b * e - d) / denominator : 0.0f;
		t = std::clamp(t, 0.0f, length);
		const float s = std::clamp(e + b * t, -halfHeight, halfHeight);
		t = std::clamp(b * s - d, 0.0f, length);
		return { t, glm::distance(from + along * t, center + up * s) };
	}

} // namespace Portals::PortalEndlessDetail
