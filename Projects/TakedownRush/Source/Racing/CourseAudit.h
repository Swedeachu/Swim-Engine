#pragma once

#include "Racing/Track.h"

#include <string>
#include <vector>

// The rules every course has to keep, checked by machine: the inspector ("TakedownRushTools
// audit"), racing_validate and the tests all ask here.
namespace TakedownRush
{

	struct LandHeights;

	struct CourseReport
	{
		std::vector<std::string> Problems; // Empty: it can ship.
		float Length = 0.0f;
		float LongestStraight = 0.0f;
		float TightestRadius = 0.0f;
		float SteepestGrade = 0.0f; // Percent, jumps left out.
		float ShortestLanding = 1e9f;
		std::vector<float> ShortcutSaving; // Metres.
	};

	// The road itself: corners, grades, landings, shortcuts, roads through each other.
	CourseReport AuditCourse(const Track& track);

	// And the land and everything on it (after BuildTerrain and the props).
	void AuditScenery(const Track& track, const LandHeights& land, const std::vector<std::string>& faults, CourseReport& report);

} // namespace TakedownRush
