#pragma once

#include <filesystem>
#include <string>

// Puts the houses, trees and landmarks of a course into its scene as entities, for people to move,
// change and add to. What it places is under the root "Scenery" and replaced each time; anything
// else in the scene stays as it is.
namespace TakedownRush
{

	// `scene`: the course's file. What was wrong, or "" with `done` saying what was placed.
	std::string DressScene(const std::filesystem::path& scene, int course, std::string& done);

} // namespace TakedownRush
