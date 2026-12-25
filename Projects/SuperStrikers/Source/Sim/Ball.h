#pragma once

#include "Sim/Rules.h"

#include <array>
#include <cstdint>

namespace SuperStrikers
{

	/// At 100% size. A little more than the real thing, to be read from the stand.
	inline constexpr float BallRadius = 0.14f;

	struct BallState
	{
		glm::vec3 Position{ 0.0f, 0.11f, 0.0f };
		glm::vec3 Velocity{ 0.0f };
		glm::vec3 Spin{ 0.0f };
		float Radius = BallRadius;
	};

	// What the ball flies through and lands on: from the sliders, the weather and the field.
	struct BallWorld
	{
		const Pitch* Field = nullptr;
		float Gravity = 9.81f;
		float Bounce = 1.0f;
		float Drag = 1.0f;
		float Grip = 1.0f;
		float Swerve = 1.0f;
		float WallBounce = 1.0f;
		float Wet = 0.0f;	 // 0..1: skids on, bounces lower.
		glm::vec3 Wind{ 0.0f };
	};

	enum class BallContact : std::uint8_t
	{
		Ground,
		Wall,	 // The boards.
		Netting, // Above them, and the roof.
		Post,
		GoalNet,
	};

	struct BallHit
	{
		BallContact What = BallContact::Ground;
		float Speed = 0.0f; // Into it.
		glm::vec3 Position{ 0.0f };
	};

	struct BallHits
	{
		std::array<BallHit, 8> List{};
		int Count = 0;

		void Add(const BallHit& hit)
		{
			if (Count < static_cast<int>(List.size()))
			{
				List[static_cast<std::size_t>(Count++)] = hit;
			}
		}
	};

	// Drag against speed: a football slips through the air more easily once it is really moving.
	float DragCoefficient(float speed);

	glm::vec3 BallAcceleration(const BallState& ball, const BallWorld& world);

	// One step of dt seconds, cut finely enough that nothing is jumped over.
	void StepBall(BallState& ball, const BallWorld& world, float dt, BallHits* hits = nullptr);

	// The whole ball over the line and under the bar: the team that has scored, or -1.
	int GoalAt(const BallState& ball, const Pitch& pitch);

	// Where it will be: every StepSeconds from now.
	struct BallPath
	{
		static constexpr int Steps = 100;
		static constexpr float StepSeconds = 1.0f / 30.0f;

		std::array<glm::vec3, Steps> Points{};
		int Count = 0;

		glm::vec3 At(float seconds) const;
	};

	void PredictBall(BallPath& path, const BallState& ball, const BallWorld& world);

	// How to strike a resting ball so that it lands on `to` (its first touch of the ground) having
	// left at `angle` (radians above the ground). No walls in the way.
	glm::vec3 SolveLob(const glm::vec3& from, const glm::vec2& to, float angle, const BallWorld& world, const glm::vec3& spin = glm::vec3(0.0f));

	// How to strike it at `speed` so that it passes through `target`.
	glm::vec3 SolveShot(const glm::vec3& from, const glm::vec3& target, float speed, const BallWorld& world, const glm::vec3& spin = glm::vec3(0.0f));

	// The speed along the ground that still has `arrive` left after `distance`.
	float SolveRoll(float distance, float arrive, const BallWorld& world);

} // namespace SuperStrikers
