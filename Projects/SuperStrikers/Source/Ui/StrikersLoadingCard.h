#pragma once

#include <string>

namespace Engine
{
	class UiRuntime;
	class Scene;
} // namespace Engine

// Super Strikers' loading screen: a fight poster of the two captains' sides, the ground and a tip,
// over a bar that never stands still. An overlay, so it stays up from one scene to the next.
namespace SuperStrikers::LoadingCard
{

	// Engine::LoadingScreen::Cover for the game's scenes.
	void Cover(Engine::UiRuntime& ui, const std::string& scene, float shown);

	// Up (true) until let go of (false), whatever the engine says. The fixture is the session's.
	void Hold(Engine::UiRuntime& ui, bool held, const std::string& scene = "StrikersMatch");

	// Once a frame while held: how far along, whether it is about to go, how much of it shows.
	void Update(Engine::Scene& scene, float dt, float progress, bool ready, float opacity = 1.0f);

} // namespace SuperStrikers::LoadingCard
