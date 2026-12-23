#pragma once

#include <string>

namespace Engine
{
	class UiRuntime;
	class Scene;
} // namespace Engine

// Man Cat's loading screen: a tip, the cat emblem and a thin bar over the skyline in the rain.
// An overlay, so it stays up from one scene to the next: the engine's LoadingScreen says how much
// of it there is while scenes switch (Cover), and the ManCatLoading scene holds it up in
// between, its reel playing behind.
namespace Game::ManCat::LoadingCard
{

	// Engine::LoadingScreen::Cover for Man Cat's scenes.
	void Cover(Engine::UiRuntime& ui, const std::string& scene, float shown);

	// Up (true) until let go of, whatever the engine says.
	void Hold(Engine::UiRuntime& ui, bool held);

	// Once a frame while held. progress: the bar.
	void Update(Engine::Scene& scene, float dt, float progress);

} // namespace Game::ManCat::LoadingCard
