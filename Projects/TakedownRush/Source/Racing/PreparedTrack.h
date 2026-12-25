#pragma once

#include "Racing/Track.h"
#include "Racing/TrackScenery.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// The course of the next race: read on helper threads while the loading screen plays, with every
// model it needs, so that starting the race is only making its entities. The last course raced on
// is kept, so a restart or a rematch has nothing to load. Main thread only.
namespace TakedownRush
{

	struct Course
	{
		int Index = -1;
		std::uint64_t Version = 0; // GetCoursesVersion when it was made.
		std::unique_ptr<Track> Road; // The scenery points at it.
		TrackScenery Scenery;
		std::vector<std::string> Models; // That its scene shows (CourseProps).
	};

	class CourseLoader
	{

	  public:

		// Starts on course `index`, unless it is there or under way. Another one that was kept
		// goes, and the files of its place with it.
		static void Begin(Engine::Scene& scene, int index);

		// Once a frame. True when all of it is on the GPU.
		static bool Update(Engine::Scene& scene);

		// 0 .. 1.
		static float GetProgress();

		// The course for `index`, waiting for it if it is not there. Null when it cannot be raced on
		// (GetError).
		static std::unique_ptr<Course> Take(Engine::Scene& scene, int index);

		static const std::string& GetError();

		// Given back after the race.
		static void Keep(std::unique_ptr<Course> course);

		// The course and car files changed: they are read again before the next course is.
		static void Reload();

		// Leaving the game: stops the work and frees what was kept.
		static void Drop(Engine::Scene& scene);

	};

	// The roads alone, for the maps in the menu and on the loading screen: all of them are made
	// on a helper thread the first time one is asked for. Null until it is there.
	const Track* FindTrackPreview(int index);

} // namespace TakedownRush
