#pragma once

#include "Racing/Making.h"
#include "Racing/RaceTypes.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// The procedural car models: the bodywork (CarBody.h), plus wheels, wrecked
// (crumpled) bodies, debris panels and trophies. Local space: -Z forward, +X right, +Y up,
// the origin at the centre of the collision box (BodyHalfExtents).
namespace TakedownRush
{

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

	// A shell the fire has been through: soot, bare scaled steel, glass gone, embers inside.
	PaletteImages MakeBurntPalette();

	// The car palette atlas (PaletteSize square): grimy swatches of paint, glass, chrome,
	// rubber and lights; `stripe` colours the stripes and decals; `brake` lights the tail lamps;
	// `dirt` 0..1 is how much road grime, dust and chips they carry.
	PaletteImages MakeCarPalette(const glm::vec3& paint, const glm::vec3& stripe, bool brake, float dirt = 0.12f);

	// What a racer's paint is laid on with: white lacquer wherever a car is painted, for a material to
	// colour. Glass, chrome, rubber and lamps are in MakeCarDetails.
	PaletteImages MakeCarLacquer();

	// The parts of a racer that no paint job changes. The tail lamps glow white, for a material to colour.
	PaletteImages MakeCarDetails();

	// What a palette is painted from.
	std::vector<SwatchPaint> MakeCarSwatches(const glm::vec3& paint, const glm::vec3& stripe, bool brake);

	inline constexpr int PaletteSize = 512;

	// A lamp is this much brighter in the middle (Grain::Emissive).
	inline constexpr float LampLens = 1.1f;

} // namespace TakedownRush
