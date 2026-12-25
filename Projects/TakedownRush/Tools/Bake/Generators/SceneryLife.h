#pragma once

#include "Racing/Making.h"
#include "Tools/Bake/Generators/SceneryProps.h"
#include "Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>

// What moves and works beside the roads: people on the roofs, cranes slewing, window cleaners,
// birds, a plane with a banner; and the plant of an ironworks town, district by district.
namespace TakedownRush
{

	// After the buildings are placed (PropSink::Roofs). Returns how many things.
	int BuildLife(const Track& track, PropSink& sink, std::uint32_t seed);

	// The parts of an industrial town, one after the other along the road.
	enum class District : std::uint8_t
	{
		Tanks,
		OilField,
		Scrapyard,
		CoalYard,
		Cooling,
		Foundry,
		Count
	};

	District DistrictAt(float distance, float length);

	// Each stands on p with its front along `yaw` (local -Z); `pick` varies it.
	void ScrapStack(FlatMesh& mesh, const glm::vec3& p, float yaw, std::uint32_t pick);
	// Four slopes in line with a square house of `half`, eaves closed below.
	void HipRoof(FlatMesh& mesh, const glm::vec3& p, const glm::mat3& turn, float half, float height, int swatch);
	void CoalHeap(FlatMesh& mesh, const glm::vec3& p, float yaw, std::uint32_t pick);
	void CoolingTower(FlatMesh& mesh, const glm::vec3& p, float radius, float height);
	void FoundryHall(PropSink& sink, const glm::vec3& p, float yaw);
	void MagnetCrane(PropSink& sink, const glm::vec3& p, float yaw);
	// A works: sheet walls, a saw-tooth roof with lights, doors, ducts and chimneys.
	void Factory(FlatMesh& mesh, const glm::vec3& p, float yaw, float halfWidth, float halfDepth, float height, std::uint32_t pick);
	void Pylon(FlatMesh& mesh, const glm::vec3& p, float yaw, float height);

} // namespace TakedownRush
