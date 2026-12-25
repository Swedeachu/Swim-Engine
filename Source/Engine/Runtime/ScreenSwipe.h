#pragma once

#include <functional>
#include <string>

namespace Engine
{
	class Scene;
} // namespace Engine

// The swipe between two screens of a game: the whole screen, menus and all, slides off to the left
// and the next one follows it in from the right, edge to edge, and settles. The old one stands
// still as a picture until the new one says it is up. Main thread only.
namespace Engine::ScreenSwipe
{

	// Keeps a picture of the screen, runs `change` (a scene loaded, a set swapped) behind it, and
	// waits for Arrive. One already under way takes the new change over.
	void Cut(Engine::Scene& scene, std::function<void()> change);

	// The same for a console command, a scene to load as a rule.
	void Go(Engine::Scene& scene, std::string command);

	// The new screen is drawn: it comes in. Nothing happens without a swipe.
	void Arrive(Engine::Scene& scene);

	// Once a frame, by the scene there is.
	void Update(Engine::Scene& scene, float realDt);

	// From Cut until the new screen has settled.
	bool Active();

	// Between the change and Arrive.
	bool Waiting();

	// Readies the shaders, or the first swipe would stutter.
	void Prepare(Engine::Scene& scene);

} // namespace Engine::ScreenSwipe
