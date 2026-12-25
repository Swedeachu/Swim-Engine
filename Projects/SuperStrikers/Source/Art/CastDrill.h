#pragma once

#include "Sim/MatchTypes.h"

// One player doing one thing over and over, without a match: what the match would say about them
// and the ball. For the menus' figures, the lab and the tests.
namespace SuperStrikers::Art
{

	struct Drill
	{
		Action Doing = Action::Move;
		int Variant = 0;
		float Speed = 0.0f;	   // Metres a second, along the heading unless Strafe turns it.
		float Strafe = 0.0f;   // Radians the way lies off the heading.
		float Turning = 0.0f;  // Radians a second.
		bool RightFoot = true;
		bool WithBall = false;
		float Side = 1.0f;	   // Lean: dives, dodges.
		bool Keeper = false;
		float Stamina = 1.0f;
		float Balance = 1.0f;
		std::uint16_t Effects = 0;
		glm::vec3 Blow{ 0.0f }; // At the start of it: what hits them (m/s) and where (Part, BodyParts.h).
		int BlowPart = 1;
	};

	// As long as a match has it (MatchPlay, MatchKeeper), and when it touches the ball.
	struct Lasts
	{
		float Length = 1.0f;
		float Contact = 0.5f;
		bool Held = false; // Goes on.
	};

	Lasts LengthOf(Action action, int variant);

	int VariantsOf(Action action);

	// `time` seconds in; the player starts at the origin with heading 0.
	void DrillAt(const Drill& drill, float time, PlayerView& player, BallView& ball);

} // namespace SuperStrikers::Art
