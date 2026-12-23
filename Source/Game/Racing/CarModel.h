#pragma once

#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/RacingTextures.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// The procedural car models: the bodywork (CarBody.h), plus wheels, wrecked
// (crumpled) bodies, debris panels and trophies. Local space: -Z forward, +X right, +Y up,
// the origin at the centre of the collision box (BodyHalfExtents).
namespace Game::Racing
{

	// Ground clearance under the collision box at rest.
	float BodyClearance(BodyStyle style);

	// Where the wheel centres sit (x and z, local), front pair first: front-left,
	// front-right, rear-left, rear-right. y is the wheel centre at rest.
	std::vector<glm::vec3> WheelPositions(BodyStyle style);

	// Width of a tyre.
	float WheelWidth(BodyStyle style, bool rear);

	FlatMesh BuildCarBody(BodyStyle style, bool wheelsBaked = false);

	// Pushed in at the front, roof dipped and panels rippled.
	FlatMesh CrumpleBody(const FlatMesh& body, BodyStyle style, std::uint32_t seed);

	// A wheel around +X, centred, for the right side (mirror for the left).
	FlatMesh BuildWheel(BodyStyle style, bool rear);

	// A loose panel or bumper for wreck debris (about 1 m).
	FlatMesh BuildDebrisPanel(int kind);

	// A trophy cup on a plinth, about 0.9 m tall; swatch gold, silver or bronze.
	FlatMesh BuildTrophy(int swatch);

	// The car palette atlas (PaletteSize square): grimy swatches of paint, glass, chrome,
	// rubber and lights; `stripe` colours the stripes and decals; `brake` lights the tail lamps;
	// `dirt` 0..1 is how much road grime, dust and chips they carry.
	PaletteImages MakeCarPalette(const CarLook& look, bool brake);

	// What the paint shader adds to a look: the colour at the edges (linear) and the flake.
	glm::vec4 PaintEffectOf(const CarLook& look);

	// A shell the fire has been through: soot, bare scaled steel, glass gone, embers inside.
	PaletteImages MakeBurntPalette();

	PaletteImages MakeCarPalette(const glm::vec3& paint, const glm::vec3& stripe, bool brake, float dirt = 0.12f);
	inline constexpr int PaletteSize = 512;

} // namespace Game::Racing
