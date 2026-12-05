#pragma once

#include "Engine/Systems/Replay/EditEffects.h"

#include <cstdint>
#include <vector>

namespace Swim::Replay
{

	// The editing-look clip effects (EffectState::Look, drawn by the renderer's ScreenLooks):
	// "Light" (S Glow, Halation, Film Bloom, God Rays, Trails), "Distort" (Lens Distortion,
	// Edge Chromatic Aberration), "Color Correction" (Contrast Curves), "Glitch" (Pixel Sort,
	// Datamosh), "Scene" (Depth Fog) and the preset "Looks" that combine them with the grade.
	// EffectLibrary appends them after its own.
	void AppendLookEffects(std::vector<EffectSpec>& list);

	// The layer sets a "mask" choice parameter names, in order: 0 everything, 1 the world
	// (everything but the viewmodel, entities and players), 2 everything but the viewmodel,
	// 3 only the viewmodel, 4 players and entities, 5 emissive, 6 projectiles, 7 the sky.
	std::uint32_t LookMaskChoice(float choice);

} // namespace Swim::Replay
