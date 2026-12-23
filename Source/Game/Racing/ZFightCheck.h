#pragma once

#include "Game/Racing/FlatMesh.h"

#include <string>
#include <vector>

namespace Game::Racing
{

	// A place where two faces of different colours lie in one plane, close enough that which of them
	// is drawn changes from pixel to pixel and frame to frame.
	struct ZFight
	{
		int SwatchA = 0;
		int SwatchB = 0;
		float Area = 0.0f; // Square metres of it, all in all.
		float Gap = 0.0f;  // The least distance between them, metres.
		glm::vec3 At{ 0.0f };
	};

	// Every such place on a mesh that can be seen from outside, one entry per pair of colours and
	// region (about 0.6 m), largest first. `gap`: how close is too close.
	std::vector<ZFight> FindZFights(const FlatMesh& mesh, float gap = 0.002f, float leastArea = 0.0004f);

	// Moves such faces apart: what was added later on top of what was there, dark linings behind.
	void SeparateLayers(FlatMesh& mesh, float gap = 0.0022f);

} // namespace Game::Racing
