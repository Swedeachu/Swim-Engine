#pragma once

#include "Game/Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

// Drives every lane of every road over the shapes the cars really touch (not over the road as it
// is drawn): a hole, a step, a barrier across a lane or another road too low overhead is what
// leaves a car stuck under a ramp, and none of it shows in the course file.
namespace Game::Racing
{

	// What the course's colliders are made of. Points as TrackScenery lays them out: a road slab is
	// top, bottom for its left and right edge at both ends; a wall is bottom, top inside and outside.
	struct DriveShape
	{
		std::vector<glm::vec3> Points; // World.
		int Road = 0;				   // The path it belongs to.
		bool Wall = false;
	};

	void CheckDriving(const Track& track, const std::vector<DriveShape>& shapes, std::vector<std::string>& faults);

} // namespace Game::Racing
