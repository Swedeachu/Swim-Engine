#pragma once

#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RaceTypes.h"

#include <glm/glm.hpp>

#include <vector>

// The bodywork of the cars: curved panels lofted through spline sections, trimmed round the
// wheel arches, with a separate glasshouse, shut lines, lamps in housings, grilles, splitters,
// sills, mirrors and pipes. Same space as CarModel.h: -Z forward, the origin at the centre of
// the collision box.
namespace Game::Racing
{

	// Without wheels; normals already smoothed.
	FlatMesh BuildBodyShell(BodyStyle style);

	// The mouths of the exhaust pipes (local), for the boost flames; empty for styles without
	// any on show.
	std::vector<glm::vec3> ExhaustPositions(BodyStyle style);

} // namespace Game::Racing
