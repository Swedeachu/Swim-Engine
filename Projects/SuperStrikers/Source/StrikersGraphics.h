#pragma once

#include "Engine/Runtime/GameGraphics.h"

namespace SuperStrikers
{

	// This game's graphics settings (strikers_graphics_profile, ...).
	inline Engine::GameGraphics::Game& GraphicsSettings()
	{
		static Engine::GameGraphics::Game& settings = Engine::GameGraphics::GetGame("strikers_", "Super Strikers");
		return settings;
	}

} // namespace SuperStrikers
