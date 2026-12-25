#pragma once

#include "Sim/MatchTypes.h"

#include <algorithm>
#include <iterator>

// The tricks: how long each takes, where it carries the player and what it asks of the feet.
namespace SuperStrikers
{

	struct SkillShape
	{
		float Length;
		float From; // Shares of it when a tackle goes through thin air.
		float To;
		float Forward; // Metres a second.
		float Side;
		float Lift;	   // How high the ball goes.
		float Lead;	   // How far in front it is at the end.
		float Boost;   // Speed carried out of it, a share of the top.
		float Hard;	   // 0..1: how much technique it asks for.
	};

	inline constexpr SkillShape Skills[] = {
		{ 0.3f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f },
		{ 0.42f, 0.15f, 0.80f, 5.0f, 2.8f, 0.0f, 0.6f, 0.95f, 0.15f },	// StepOver
		{ 0.36f, 0.10f, 0.75f, 5.2f, 3.4f, 0.0f, 0.6f, 0.90f, 0.10f },	// BodyFeint
		{ 0.46f, 0.10f, 0.85f, -3.2f, 0.0f, 0.0f, 0.4f, 0.55f, 0.10f }, // DragBack
		{ 0.62f, 0.08f, 0.88f, 4.6f, 2.2f, 0.0f, 0.6f, 1.00f, 0.45f },	// Roulette
		{ 0.44f, 0.18f, 0.85f, 5.2f, 4.0f, 0.0f, 0.7f, 1.05f, 0.60f },	// ElasticoOut
		{ 0.46f, 0.15f, 0.90f, 6.8f, 0.0f, 0.55f, 1.3f, 1.10f, 0.40f }, // HeelFlick
		{ 0.80f, 0.15f, 0.92f, 6.6f, 0.0f, 2.30f, 1.3f, 1.10f, 0.80f }, // Rainbow
		{ 0.50f, 0.12f, 0.90f, 6.4f, 1.1f, 0.0f, 1.6f, 1.05f, 0.50f },	// Nutmeg
		{ 0.40f, 0.10f, 0.75f, 1.6f, 4.2f, 0.0f, 0.4f, 0.60f, 0.10f },	// BallRoll
		{ 0.44f, 0.20f, 0.80f, 3.4f, 1.6f, 0.0f, 0.5f, 0.90f, 0.20f },	// FakeShot
		{ 0.44f, 0.15f, 0.85f, 7.0f, 0.0f, 0.0f, 1.0f, 1.10f, 0.35f },	// HeelToHeel
		{ 0.46f, 0.08f, 0.95f, 5.0f, 0.0f, 0.70f, 0.8f, 0.90f, 0.30f }, // Scoop
		{ 0.55f, 0.12f, 0.92f, 7.4f, 0.0f, 0.0f, 0.9f, 1.10f, 0.35f },	// WallPop
		{ 0.95f, 0.10f, 0.80f, 0.4f, 0.0f, 1.10f, 0.4f, 0.40f, 0.55f }, // AroundWorld
		{ 0.62f, 0.12f, 0.92f, 6.0f, 0.0f, 1.90f, 1.1f, 1.05f, 0.65f }, // SombreroFlick
	};

	static_assert(std::size(Skills) == static_cast<std::size_t>(SkillMove::Count));

	inline const SkillShape& ShapeOf(std::uint8_t move) { return Skills[std::min<std::size_t>(move, std::size(Skills) - 1)]; }

} // namespace SuperStrikers
