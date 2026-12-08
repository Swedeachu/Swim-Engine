#pragma once

#include "Game/ThemedPause.h"

#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	class UiRuntime;
} // namespace Engine

// Man Cat's pause screen and settings: the shared themed pause in the case-file look (near-black
// glass, cyan for what can be changed), and the pages the title screen's settings reuse.
namespace Game::ManCat
{

	struct Settings
	{
		float Look = 0.5f;	  // 0 .. 1: mouse and stick speed, 0.5 the default.
		float Shake = 1.0f;	  // Camera shake.
		float Effects = 1.0f; // Zooms, flashes, chromatic kicks on hits.
		bool InvertY = false;
		bool SlowMotion = true; // Finishers and big hits slow time.

		float LookScale() const { return 0.3f + Look * 1.4f; }
	};

	// Kept for the run (both the title screen and the game read it).
	Settings& GetSettings();

	PauseTheme MakePauseTheme(const Engine::UiRuntime& ui, std::string title, std::string subtitle);

	// CONTROLS, AUDIO and GAMEPLAY.
	std::vector<PausePage> MakeSettingsPages(Engine::Scene& scene);

} // namespace Game::ManCat
