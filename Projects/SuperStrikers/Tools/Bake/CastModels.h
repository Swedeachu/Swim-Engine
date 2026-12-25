#pragma once

#include "Art/CastBody.h"
#include "Tools/Bake/CastSculpt.h"

#include <cstdint>

// The cast itself: twelve captains, and for each side one kind of minion and one of keeper.
namespace SuperStrikers::Art
{

	struct Character
	{
		Sculpture Body;
		Manner Style;
		int Texels = 1024;
		int Triangles = 14000; // All 36 bodies together fit the renderer's pool for skinned meshes (2^18 corners).
	};

	Character MakeCharacter(int team, Part part, bool away);

	// The shirt's own colours, as they are worn (sRGB).
	struct KitColors
	{
		glm::vec3 Shirt;
		glm::vec3 Trim;
		glm::vec3 Shorts;
		glm::vec3 Socks;
		glm::vec3 Number;
		glm::vec3 Accent;
	};

	KitColors ColorsOf(int team, Part part, bool away);

	// The ice somebody is frozen into, and the ball: made the same way.
	Sculpture MakeIceBlock();

} // namespace SuperStrikers::Art
