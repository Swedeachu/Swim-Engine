#pragma once

#include "Game/Racing/FlatMesh.h"

// The big actors of the stunt jumps, modelled closely: the camera goes right past them.
// Environment palette (SceneryProps.h); the front of each is -Z.
namespace Game::Racing
{

	// Seven and a half metres, mouth open.
	FlatMesh SharkMesh();

	// Forty metres, wheels and flaps down for the approach.
	FlatMesh AirlinerMesh();

	FlatMesh BiplaneMesh(int paint);

	// Up from the origin, its tip curling over towards -X.
	FlatMesh TentacleMesh(float length, float thick, float curl);

	// What drives and stands under a jump. On its wheels at y = 0.
	FlatMesh CommuterMesh(int paint, bool lit);
	FlatMesh LorryMesh(int cab, int box, bool lit);
	FlatMesh TankerMesh(int paint);
	FlatMesh RailCarMesh(bool front);
	FlatMesh LocomotiveMesh(); // Steam, driving towards -Z, its rails at y = 0.
	FlatMesh TankCarMesh();

	// By name, for looking at them alone (racing_mesh). Empty if there is none.
	FlatMesh SetPieceModel(const char* name);

} // namespace Game::Racing
