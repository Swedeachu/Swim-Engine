#pragma once

#include "Racing/RaceDirector.h"

namespace Swim::Input
{
	class InputSystem;
}

// What the controller shakes with: the knocks, takedowns and landings of the player's car, and a
// light purr for what goes on (a wall, a hard drift).
namespace TakedownRush
{

	class RaceRumble
	{

	  public:

		// `player`: the index of the player's car.
		void OnEvent(Swim::Input::InputSystem& input, const RaceEvent& event, int player, const RaceCar& me);

		void Update(Swim::Input::InputSystem& input, const RaceCar& me, float dt);

	  private:

		float next = 0.0f; // Until the purr is asked for again.
		bool boosting = false;
		float boostOff = 10.0f; // Seconds since the boost last burned.
		bool grounded = true;
	};

} // namespace TakedownRush
