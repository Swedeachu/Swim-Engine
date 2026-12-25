#pragma once

#include "Tools/Bake/CastSculpt.h"

// The ball: a street ball of fourteen stitched panels in the home side's colours, a metre in
// radius, drawn as big as the match says.
namespace SuperStrikers::Art
{

	struct BallModel
	{
		Engine::ProceduralMeshes::SkinnedMeshData Mesh; // One joint: its spin and its squash.
		int Width = 0;
		int Height = 0;
		std::vector<std::uint8_t> Color;
		std::vector<std::uint8_t> Surface; // r shade, g roughness, b metal.
		std::vector<std::uint8_t> Normal;
		std::vector<std::uint8_t> Glow;	   // The seams bright, the panels a little: times what heats it.
	};

	BallModel MakeBall(int team, const Share& share = {});

} // namespace SuperStrikers::Art
