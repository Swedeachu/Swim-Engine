#pragma once

#include <cstdint>
#include <string>

namespace Engine
{
	class UiRuntime;
	class Scene;
} // namespace Engine

// Takedown Rush's loading screen: where we are going, a driving tip and a hazard-striped bar, over
// the reel, always live. It is an overlay, so it stays up from one scene to the
// next: the engine's LoadingScreen says how much of it there is while scenes switch (Cover), and
// the RacingRace scene holds it up in between, its reel playing behind.
namespace Game::Racing::LoadingCard
{

	// Engine::LoadingScreen::Cover for the racing scenes.
	void Cover(Engine::UiRuntime& ui, const std::string& scene, float shown);

	// Up (true) until let go of, whatever the engine says.
	void Hold(Engine::UiRuntime& ui, bool held, const std::string& scene = "RacingRace");

	// Once a frame while held. progress: the
	// bar; ready: about to go; opacity: of the card itself.
	void Update(Engine::Scene& scene, float dt, float progress, bool ready, float opacity = 1.0f);

	// The hazard stripes' texture, once it is on the GPU (whoever sees that first says so).
	void SetArt(std::uint32_t hazard, std::uint32_t sampler);

	// Hides the scene behind the card until there is a whole picture of it (1), or lets it be
	// seen (0): it fades from one to the other.
	void SetBacking(bool hidden);

} // namespace Game::Racing::LoadingCard
