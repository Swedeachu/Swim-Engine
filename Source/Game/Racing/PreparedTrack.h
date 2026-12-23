#pragma once

#include "Game/Racing/Track.h"
#include "Game/Racing/TrackScenery.h"

#include <filesystem>
#include <memory>

namespace Engine
{
	struct RenderServices;
} // namespace Engine

// The course of the next race: worked out on helper threads while the loading screen plays,
// then handed to the renderer a little every frame, so that starting the race is only making
// its entities. The last course raced on is kept, so a restart or a rematch has nothing to
// load. Main thread only.
namespace Game::Racing
{

	struct Course
	{
		int Index = -1;
		std::unique_ptr<Track> Road; // The scenery points at it.
		TrackScenery Scenery;
	};

	class CourseLoader
	{

	  public:

		// Starts on course `index`, unless it is there or under way. Another one that was kept
		// goes. `render` may be null (no renderer).
		static void Begin(Engine::RenderServices* render, const std::filesystem::path& textures, int index);

		// Once a frame. True when all of it is on the GPU.
		static bool Update(Engine::RenderServices* render);

		// 0 .. 1.
		static float GetProgress();

		// The course for `index`, waiting for it (or making it) if it is not there.
		static std::unique_ptr<Course> Take(Engine::RenderServices* render, const std::filesystem::path& textures, int index);

		// Given back after the race.
		static void Keep(std::unique_ptr<Course> course);

		// The course files changed: they are read again before the next course is made.
		static void Reload();

		// Leaving the game: stops the work and frees what was kept.
		static void Drop(Engine::RenderServices* render);

	};

	// The roads alone, for the maps in the menu and on the loading screen: all of them are made
	// on a helper thread the first time one is asked for. Null until it is there.
	const Track* FindTrackPreview(int index);

} // namespace Game::Racing
