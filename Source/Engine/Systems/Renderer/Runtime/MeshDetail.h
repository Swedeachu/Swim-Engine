#pragma once

#include "Engine/Assets/MeshAsset.h"

namespace Engine
{

	// Coarser detail levels for a mesh built out of many separate pieces (a stretch of street and
	// everything on it). Level by level the pieces too thin to see are left out: handrails first,
	// then window frames and lamp arms, then whole street lamps. The renderer changes level when
	// what is missing would cover less than about a pixel, so a view, a shadow map and a small
	// reflection probe each draw only what they can show.
	// Does nothing for a mesh that has no small pieces, or more than one primitive.
	void AddDetailLevels(Swim::Assets::MeshAsset& mesh);

} // namespace Engine
