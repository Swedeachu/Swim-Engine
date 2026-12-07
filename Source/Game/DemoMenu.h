#pragma once

#include "Engine/Runtime/PauseMenu.h"

#include <string>
#include <vector>

namespace Game
{

	// The demos' own volume: starts in the middle, and is kept. Every scene applies it.
	void ApplyVolume(Engine::Scene& scene);

	// Sets the master volume and keeps it (so the next scene's ApplyVolume does not undo it).
	void SetDemoVolume(Engine::Scene& scene, float volume);

	// Applies the volume too. The pause screen of a demo leads back to the menu, and can change the volume.
	void BuildPauseMenu(Engine::PauseMenu& menu, Engine::Scene& scene, std::string title, std::vector<std::string> controls = {},
		std::string menuScene = "MainMenu", std::string menuTitle = "Main menu");

} // namespace Game
