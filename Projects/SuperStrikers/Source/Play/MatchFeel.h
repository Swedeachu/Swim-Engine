#pragma once

#include "Sim/MatchTypes.h"

namespace Swim::Input
{
	class InputSystem;
}

// What is felt rather than seen: the controller in the hands, and the ground under the camera.
// How much, goes by how much is at stake.
namespace SuperStrikers
{

	// Of the match being shown.
	struct MatchWeight
	{
		bool Halves = true;	   // Two of them.
		bool Knockout = false; // The loser goes home.
		bool Final = false;
	};

	// 0.2 a goal like any other .. 1 the one that decides a final. `view` with the goal counted.
	float Stakes(const MatchSnapshot& view, int team, int worth, const MatchWeight& weight);

	class MatchFeel
	{

	  public:

		void Reset() { *this = {}; }

		// side: the person's, or -1 watching. stakes: of a goal, else unused.
		void OnEvent(const MatchEvent& event, const MatchSnapshot& view, int side, float stakes, Swim::Input::InputSystem* input);

		// Once a frame while it is not paused. charge: 0..1, a shot the person is winding up.
		void Update(const MatchSnapshot& view, int side, float realDt, Swim::Input::InputSystem* input);

		// How far the stands have the ground moving, 0..1, and how high it is just now, -1..1.
		float Quake() const { return quake; }

		float Beat() const;

	  private:

		float quake = 0.0f; // Of a crowd that jumps.
		float fall = 0.3f;	// Lost a second.
		float clock = 0.0f;
		bool ready = false; // The shot was wound up all the way.

	};

} // namespace SuperStrikers
