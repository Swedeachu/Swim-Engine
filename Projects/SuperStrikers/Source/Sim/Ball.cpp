#include "Sim/Ball.h"

namespace SuperStrikers
{

	namespace
	{

		constexpr float AirFactor = 0.5f * 1.2f * 0.0380f / 0.43f; // Half rho A / m of a football.
		constexpr float RollBase = 1.1f;  // m/s^2 on dry ground,
		constexpr float RollSpeed = 0.17f; // and per m/s.
		constexpr float LongestStep = 0.05f; // Metres between looks.

		float RollDrag(float speed, const BallWorld& world) { return (RollBase + RollSpeed * speed) * world.Grip * (1.0f - 0.35f * world.Wet); }

		// Off a flat thing: `normal` out of it.
		void Reflect(BallState& ball, const glm::vec3& normal, float bounce, float slide)
		{
			const float into = glm::dot(ball.Velocity, normal);

			if (into >= 0.0f)
			{
				return;
			}

			const glm::vec3 along = ball.Velocity - normal * into;
			ball.Velocity = along * slide - normal * into * bounce;
			// The surface drags at the skin of the ball: spin and slide trade a little.
			ball.Spin = glm::mix(ball.Spin, glm::cross(normal, along) / ball.Radius, 0.35f);
		}

		void HitPost(BallState& ball, const glm::vec3& a, const glm::vec3& b, float radius, BallHits* hits)
		{
			const glm::vec3 ab = b - a;
			const float t = std::clamp(glm::dot(ball.Position - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
			const glm::vec3 away = ball.Position - (a + ab * t);
			const float d = glm::length(away);
			const float reach = radius + ball.Radius;

			if (d >= reach || d < 1.0e-5f)
			{
				return;
			}

			const glm::vec3 n = away / d;
			const float into = -glm::dot(ball.Velocity, n);
			ball.Position += n * (reach - d);

			if (into > 0.0f)
			{
				if (hits && into > 0.6f)
				{
					hits->Add({ BallContact::Post, into, ball.Position });
				}

				Reflect(ball, n, 0.72f, 0.96f);
			}
		}

		constexpr float NetTopShare = 0.42f; // How deep the goal is under its bar, of its depth.
		constexpr float NetGive = 0.22f;

		// The strings: they give, and take nearly all of it.
		void HitNet(BallState& ball, float penetration, const glm::vec3& normal, BallHits* hits)
		{
			const float into = -glm::dot(ball.Velocity, normal);
			ball.Position += normal * penetration;

			if (into > 0.0f)
			{
				if (hits && into > 1.5f)
				{
					hits->Add({ BallContact::GoalNet, into, ball.Position });
				}

				Reflect(ball, normal, 0.12f, 0.45f);
			}
		}

		void Collide(BallState& ball, const BallWorld& world, const glm::vec3& before, BallHits* hits)
		{
			const Pitch& pitch = *world.Field;
			const float r = ball.Radius;
			const float bounce = 0.63f * world.Bounce * (1.0f - 0.22f * world.Wet);

			// The ground.
			if (ball.Position.y < r)
			{
				ball.Position.y = r;

				if (ball.Velocity.y < 0.0f)
				{
					const float speed = -ball.Velocity.y;

					if (speed > 0.9f)
					{
						if (hits)
						{
							hits->Add({ BallContact::Ground, speed, ball.Position });
						}

						Reflect(ball, { 0.0f, 1.0f, 0.0f }, std::min(bounce, 0.95f), 0.93f + 0.05f * world.Wet);
					}
					else
					{
						ball.Velocity.y = 0.0f;
					}
				}
			}

			const float side = ball.Position.x >= 0.0f ? 1.0f : -1.0f;
			const float line = pitch.HalfLength;
			const float beyond = ball.Position.x * side - line;
			const bool wasBehind = before.x * side > line;

			// The goal's frame.
			if (beyond > -0.6f && beyond < 0.6f)
			{
				const float x = side * line;
				const float w = pitch.GoalHalfWidth + pitch.PostRadius;
				const float h = pitch.GoalHeight + pitch.PostRadius;
				HitPost(ball, { x, 0.0f, -w }, { x, h, -w }, pitch.PostRadius, hits);
				HitPost(ball, { x, 0.0f, w }, { x, h, w }, pitch.PostRadius, hits);
				HitPost(ball, { x, h, -w }, { x, h, w }, pitch.PostRadius, hits);
			}

			// The way in is as wide as the posts' middles: between those and their outer edges only the
			// posts themselves count, or the flat of the boards would throw a ball that rubs along one.
			const float openZ = pitch.GoalHalfWidth + pitch.PostRadius;
			const float openY = pitch.GoalHeight + pitch.PostRadius;
			const bool mouth = std::abs(ball.Position.z) < openZ && ball.Position.y < openY;
			const bool frame = std::abs(ball.Position.z) < openZ + pitch.PostRadius && ball.Position.y < openY + pitch.PostRadius;
			const bool wasIn = wasBehind && std::abs(before.z) <= openZ && before.y <= openY && before.x * side < line + pitch.GoalDepth + NetGive;

			if (beyond > 0.0f && (mouth || wasIn) && (wasIn || !wasBehind))
			{
				// In the goal: kept there by its net.
				// Its back leans: deep at the ground, shallow under the bar, as the frame does
				// (Art/GoalNets.h), and gives a little before it holds.
				const float lean = pitch.GoalDepth * (1.0f - NetTopShare) / pitch.GoalHeight;
				const float steep = std::sqrt(1.0f + lean * lean);
				const float through = (ball.Position.x * side + lean * ball.Position.y - line - pitch.GoalDepth - NetGive) / steep + r;

				if (through > 0.0f)
				{
					HitNet(ball, through, glm::vec3(-side, -lean, 0.0f) / steep, hits);
				}

				if (beyond > r)
				{
					const float wide = std::abs(ball.Position.z) - (openZ - r);

					if (wide > 0.0f)
					{
						HitNet(ball, wide, { 0.0f, 0.0f, ball.Position.z > 0.0f ? -1.0f : 1.0f }, hits);
					}

					const float high = ball.Position.y - (openY - r);

					if (high > 0.0f)
					{
						HitNet(ball, high, { 0.0f, -1.0f, 0.0f }, hits);
					}
				}

				return;
			}

			if (pitch.Walls)
			{
				const bool boards = ball.Position.y < pitch.WallHeight + r;
				const float give = (boards ? 0.74f : 0.42f) * world.WallBounce;
				const float slide = boards ? 0.95f : 0.85f;
				const auto wall = [&](const glm::vec3& normal, float depth)
				{
					const float into = -glm::dot(ball.Velocity, normal);
					ball.Position += normal * depth;

					if (into > 0.0f)
					{
						if (hits && into > 1.0f)
						{
							hits->Add({ boards ? BallContact::Wall : BallContact::Netting, into, ball.Position });
						}

						Reflect(ball, normal, std::min(give, 0.98f), slide);
					}
				};
				const float cornerX = pitch.HalfLength - pitch.CornerRadius;
				const float cornerZ = pitch.HalfWidth - pitch.CornerRadius;
				const glm::vec2 past(std::abs(ball.Position.x) - cornerX, std::abs(ball.Position.z) - cornerZ);

				if (past.x > 0.0f && past.y > 0.0f && pitch.CornerRadius > r)
				{
					const float out = Length(past) + r - pitch.CornerRadius;

					if (out > 0.0f)
					{
						const glm::vec2 n = Unit(past);
						wall({ -n.x * side, 0.0f, ball.Position.z > 0.0f ? -n.y : n.y }, out);
					}
				}
				else
				{
					if (std::abs(ball.Position.z) + r > pitch.HalfWidth)
					{
						wall({ 0.0f, 0.0f, ball.Position.z > 0.0f ? -1.0f : 1.0f }, std::abs(ball.Position.z) + r - pitch.HalfWidth);
					}

					if (beyond + r > 0.0f && !frame)
					{
						wall({ -side, 0.0f, 0.0f }, beyond + r);
					}
				}

				if (ball.Position.y + r > pitch.RoofHeight && ball.Velocity.y > 0.0f)
				{
					ball.Position.y = pitch.RoofHeight - r;

					if (hits)
					{
						hits->Add({ BallContact::Netting, ball.Velocity.y, ball.Position });
					}

					Reflect(ball, { 0.0f, -1.0f, 0.0f }, 0.3f, 0.8f);
				}
			}
			else if (beyond > 0.0f && beyond < pitch.GoalDepth && std::abs(ball.Position.z) < pitch.GoalHalfWidth + r && ball.Position.y < pitch.GoalHeight + r)
			{
				// Against the net from outside: off the way it came.
				if (std::abs(before.z) >= pitch.GoalHalfWidth)
				{
					HitNet(ball, pitch.GoalHalfWidth + r - std::abs(ball.Position.z), { 0.0f, 0.0f, ball.Position.z > 0.0f ? 1.0f : -1.0f }, hits);
				}
				else if (before.y >= pitch.GoalHeight)
				{
					HitNet(ball, pitch.GoalHeight + r - ball.Position.y, { 0.0f, 1.0f, 0.0f }, hits);
				}
			}
		}

	} // namespace

	float DragCoefficient(float speed) { return Mix(0.47f, 0.22f, SmoothStep(11.0f, 18.0f, speed)); }

	glm::vec3 BallAcceleration(const BallState& ball, const BallWorld& world)
	{
		const glm::vec3 air = ball.Velocity - world.Wind;
		const float speed = glm::length(air);
		glm::vec3 pull(0.0f, -world.Gravity, 0.0f);

		if (speed > 0.1f)
		{
			pull -= air * (AirFactor * DragCoefficient(speed) * world.Drag * speed);
			const float spin = glm::length(ball.Spin);

			if (spin > 0.5f)
			{
				const float lift = std::min(0.30f, spin * 0.11f / speed) * 1.5f;
				const glm::vec3 side = glm::cross(ball.Spin / spin, air / speed);
				pull += side * (AirFactor * lift * world.Swerve * speed * speed);
			}
		}

		return pull;
	}

	void StepBall(BallState& ball, const BallWorld& world, float dt, BallHits* hits)
	{
		const float speed = glm::length(ball.Velocity) + 1.0f;
		const int steps = std::clamp(static_cast<int>(speed * dt / LongestStep) + 1, 1, 48);
		const float h = dt / static_cast<float>(steps);

		for (int i = 0; i < steps; ++i)
		{
			const glm::vec3 before = ball.Position;
			const bool grounded = ball.Position.y <= ball.Radius + 0.002f && ball.Velocity.y <= 0.05f;

			if (grounded)
			{
				const glm::vec2 flat = Flat(ball.Velocity);
				const float v = Length(flat);
				ball.Position.y = ball.Radius;
				ball.Velocity.y = 0.0f;

				if (v > 1.0e-3f)
				{
					// Grass lets a sliced ball curl a little as it rolls.
					const glm::vec2 curl = glm::vec2(-flat.y, flat.x) / v * (-ball.Spin.y * 0.012f * world.Swerve * std::min(v, 10.0f) * 0.1f);
					const float left = std::max(0.0f, v - RollDrag(v, world) * h);
					const glm::vec2 now = flat / v * left + curl * h;
					ball.Velocity = { now.x, 0.0f, now.y };
					const glm::vec3 rolling = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), ball.Velocity) / ball.Radius;
					ball.Spin = glm::mix(ball.Spin, rolling + glm::vec3(0.0f, ball.Spin.y, 0.0f), std::min(1.0f, 10.0f * h));
				}
				else
				{
					ball.Velocity = glm::vec3(0.0f);
					ball.Spin *= std::max(0.0f, 1.0f - 6.0f * h);
				}

				ball.Spin.y *= std::max(0.0f, 1.0f - 1.5f * h);
				ball.Position += ball.Velocity * h;
			}
			else
			{
				const glm::vec3 pull = BallAcceleration(ball, world);
				ball.Position += ball.Velocity * h + pull * (0.5f * h * h);
				ball.Velocity += pull * h;
				ball.Spin *= 1.0f - 0.18f * h;
			}

			if (world.Field)
			{
				Collide(ball, world, before, hits);
			}
			else if (ball.Position.y < ball.Radius)
			{
				ball.Position.y = ball.Radius;
				ball.Velocity.y = std::abs(ball.Velocity.y) * 0.6f;
			}
		}
	}

	int GoalAt(const BallState& ball, const Pitch& pitch)
	{
		if (std::abs(ball.Position.z) > pitch.GoalHalfWidth || ball.Position.y > pitch.GoalHeight || std::abs(ball.Position.x) > pitch.HalfLength + pitch.GoalDepth + 0.5f)
		{
			return -1;
		}

		return ball.Position.x > pitch.HalfLength + ball.Radius ? 0 : (ball.Position.x < -pitch.HalfLength - ball.Radius ? 1 : -1);
	}

	glm::vec3 BallPath::At(float seconds) const
	{
		if (Count == 0)
		{
			return glm::vec3(0.0f);
		}

		const float at = std::clamp(seconds / StepSeconds, 0.0f, static_cast<float>(Count - 1));
		const int i = std::min(static_cast<int>(at), Count - 1);
		const int j = std::min(i + 1, Count - 1);
		return glm::mix(Points[static_cast<std::size_t>(i)], Points[static_cast<std::size_t>(j)], at - static_cast<float>(i));
	}

	void PredictBall(BallPath& path, const BallState& ball, const BallWorld& world)
	{
		BallState copy = ball;
		path.Count = BallPath::Steps;

		for (int i = 0; i < BallPath::Steps; ++i)
		{
			path.Points[static_cast<std::size_t>(i)] = copy.Position;

			if (glm::dot(copy.Velocity, copy.Velocity) > 1.0e-4f || copy.Position.y > copy.Radius + 0.01f)
			{
				StepBall(copy, world, BallPath::StepSeconds);
			}
		}
	}

	glm::vec3 SolveLob(const glm::vec3& from, const glm::vec2& to, float angle, const BallWorld& world, const glm::vec3& spin)
	{
		BallWorld open = world;
		open.Field = nullptr;
		glm::vec2 aim = to - Flat(from);
		const float distance = std::max(Length(aim), 0.5f);
		const glm::vec2 wanted = to;
		float speed = std::sqrt(distance * world.Gravity / std::max(std::sin(2.0f * angle), 0.15f)) * 1.04f;
		glm::vec2 direction = Unit(aim);

		for (int round = 0; round < 6; ++round)
		{
			BallState ball;
			ball.Position = from;
			ball.Velocity = Ground(direction * (speed * std::cos(angle)), speed * std::sin(angle));
			ball.Spin = spin;

			for (int i = 0; i < 300; ++i)
			{
				const glm::vec3 pull = BallAcceleration(ball, open);
				ball.Position += ball.Velocity * (1.0f / 60.0f) + pull * (0.5f / 3600.0f);
				ball.Velocity += pull * (1.0f / 60.0f);

				if (ball.Position.y < ball.Radius && ball.Velocity.y < 0.0f)
				{
					break;
				}
			}

			const glm::vec2 landed = Flat(ball.Position) - Flat(from);
			const float got = std::max(Length(landed), 0.2f);
			speed *= std::clamp(std::sqrt(distance / got), 0.7f, 1.4f);
			direction = Unit(direction + (Unit(wanted - Flat(from)) - Unit(landed)));
		}

		return Ground(direction * (speed * std::cos(angle)), speed * std::sin(angle));
	}

	glm::vec3 SolveShot(const glm::vec3& from, const glm::vec3& target, float speed, const BallWorld& world, const glm::vec3& spin)
	{
		BallWorld open = world;
		open.Field = nullptr;
		glm::vec3 aim = target;
		const glm::vec2 toward = Unit(Flat(target - from));
		const float distance = glm::dot(Flat(target - from), toward);

		for (int round = 0; round < 5; ++round)
		{
			BallState ball;
			ball.Position = from;
			ball.Velocity = glm::normalize(aim - from) * speed;
			ball.Spin = spin;

			for (int i = 0; i < 240; ++i)
			{
				const glm::vec3 pull = BallAcceleration(ball, open);
				const glm::vec3 before = ball.Position;
				ball.Position += ball.Velocity * (1.0f / 120.0f) + pull * (0.5f / 14400.0f);
				ball.Velocity += pull * (1.0f / 120.0f);
				const float now = glm::dot(Flat(ball.Position - from), toward);

				if (now >= distance)
				{
					const float then = glm::dot(Flat(before - from), toward);
					ball.Position = glm::mix(before, ball.Position, (distance - then) / std::max(now - then, 1.0e-5f));
					break;
				}
			}

			const glm::vec3 miss = target - ball.Position;
			aim += glm::clamp(miss, glm::vec3(-3.0f), glm::vec3(3.0f));
			// Never into the ground on purpose, never at the sky.
			aim.y = std::clamp(aim.y, 0.05f, from.y + distance * 0.9f + 1.0f);
		}

		return glm::normalize(aim - from) * speed;
	}

	float SolveRoll(float distance, float arrive, const BallWorld& world)
	{
		// v dv/dx = -(a + b v), stepped back from the far end.
		float v = std::max(arrive, 0.5f);
		constexpr int Steps = 12;
		const float dx = distance / Steps;

		for (int i = 0; i < Steps; ++i)
		{
			v += RollDrag(v, world) * dx / v;
		}

		return v;
	}

} // namespace SuperStrikers
