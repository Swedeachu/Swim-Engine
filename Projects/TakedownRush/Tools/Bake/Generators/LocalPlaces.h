#pragma once

#include "Tools/Bake/Generators/SceneryProps.h"
#include "Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>

// Places people work and play in beside the road, each region its own: a sawmill in the forest,
// pools and a big wheel on the coast, a motel and a mine in the desert.
namespace TakedownRush
{

	struct LocalPlace
	{
		const char* Name;
		float HalfWidth; // Along the road.
		float HalfDepth;
		float Back; // Metres from the road's edge to its front.
		// p: the middle, on level ground; the front (local -Z) faces the road.
		void (*Build)(PropSink& sink, const glm::vec3& p, float yaw, std::uint32_t pick);
	};

	// In the order they come along the road; empty where the town fills the roadside already.
	std::span<const LocalPlace> LocalPlacesOf(Scenery kind);

} // namespace TakedownRush
