#pragma once

#include <cstdint>
#include <vector>

// Things breaking, worked out from what they are made of: every piece is a body with its own modes
// (a plank, a sheet of steel, a pane), set ringing by the crackle of the break and by each knock
// against the road afterwards.
namespace TakedownRush
{

	// The first seven are those of BreakKind.
	enum class Breaking : std::uint8_t
	{
		Planks,	   // Crates, barriers, benches: boards that snap and clatter down.
		Billboard, // The same and more of it, with a skin of sheet steel.
		Cart,	   // Sheet metal folding, and what was on it.
		Drums,	   // Hollow steel barrels.
		Boxes,	   // Cardboard.
		Straw,
		Cafe,	   // Light wood, crockery and glass.
		CarCrash,  // Bodywork at speed.
		CarHit,	   // A panel dented.
		Glass,	   // A side window.
		Landing,   // Four tyres and the springs.
		Count
	};

	// Mono, -1..1.
	std::vector<float> MakeBreakSound(Breaking kind, int take, int rate);

} // namespace TakedownRush
