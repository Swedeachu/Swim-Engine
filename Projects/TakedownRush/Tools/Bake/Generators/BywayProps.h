#pragma once

#include "Racing/Byways.h"
#include "Racing/Making.h"

// The shapes of what stands along the shortcuts (Racing/Byways.h says where).
namespace TakedownRush
{

	struct PropSink;

	// A thing in one piece (a board without its printed face), standing on the origin.
	FlatMesh BuildLoose(LooseKind kind);

	FlatMesh BuildLoosePiece(int piece);

	// The bullseye over the barrier at each takedown spot, and what stands along the shortcuts.
	int DressByways(const Track& track, PropSink& sink);

} // namespace TakedownRush
