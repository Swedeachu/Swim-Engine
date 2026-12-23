#include "Game/Racing/RaceAi.h"
#include "Game/Racing/RaceCommands.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Game::Racing
{

	namespace
	{

		float Wrap(float value, float length)
		{
			if (length <= 0.0f)
			{
				return value;
			}

			value = std::fmod(value, length);
			return value < 0.0f ? value + length : value;
		}

		float Approach(float value, float target, float step)
		{
			return value < target ? std::min(value + step, target) : std::max(value - step, target);
		}

	} // namespace

	void CpuDriver::Reset(const DriverStyle& value, std::uint32_t seed)
	{
		style = value;
		rng = seed * 2654435761u + 0x9e3779b9u;
		rng = rng ? rng : 1u;
		plannedPath = 0;
		decidedBranch = -1;
		laneBias = (Random() - 0.5f) * 4.0f;
		dodge = 0.0f;
		attackUntil = -1.0f;
		attackCar = -1;
		reverseUntil = -1.0f;
		wobble = 0.0f;
		wobbleTime = Random() * 10.0f;
		boostHold = 0.0f;
	}

	float CpuDriver::Random()
	{
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return static_cast<float>(rng & 0xffffffu) / static_cast<float>(0x1000000u);
	}

	glm::vec3 CpuDriver::RoutePoint(const RaceCar& self, const Track& track, float ahead, float lateral, TrackFrame* frameOut) const
	{
		const TrackLocation& location = self.Location;

		if (!location.Valid)
		{
			if (frameOut)
			{
				*frameOut = {};
				frameOut->Position = self.Position + self.Forward() * ahead;
				frameOut->Forward = self.Forward();
				frameOut->Right = self.Right();
			}

			return self.Position + self.Forward() * ahead;
		}

		const TrackPath& main = track.Main();
		TrackFrame frame;

		if (location.Path > 0)
		{
			const TrackPath& branch = track.GetPath(location.Path);
			const float s = location.Along + ahead;
			frame = s <= branch.Length ? track.Sample(location.Path, s)
									   : track.Sample(0, main.Samples[static_cast<std::size_t>(branch.ExitIndex)].Distance + (s - branch.Length));
		}
		else if (plannedPath > 0 && plannedPath < track.GetPathCount())
		{
			const TrackPath& branch = track.GetPath(plannedPath);
			const float entry = main.Samples[static_cast<std::size_t>(branch.EntryIndex)].Distance;
			const float d = Wrap(entry - location.Along, main.Length);

			if (ahead > d && d < main.Length * 0.5f)
			{
				const float s = ahead - d;
				frame = s <= branch.Length ? track.Sample(plannedPath, s)
										   : track.Sample(0, main.Samples[static_cast<std::size_t>(branch.ExitIndex)].Distance + (s - branch.Length));
			}
			else
			{
				frame = track.Sample(0, location.Along + ahead);
			}
		}
		else
		{
			frame = track.Sample(0, location.Along + ahead);
		}

		if (frameOut)
		{
			*frameOut = frame;
		}

		const float room = std::max(0.0f, frame.HalfWidth - 1.6f);
		return frame.Position + frame.Right * std::clamp(lateral, -room, room);
	}

	float CpuDriver::CornerSpeed(const RaceCar& self, const Track& track, float lookAhead) const
	{
		const float grip = std::sqrt(std::max(self.Tuning.Grip, 1.0f) / 9.0f);
		// Corners were taken at 75-95% of the layout speed while the cars grip ~3.9 g (the
		// layouts assume 2.4 g), so the player left every rival behind in the bends. Now at
		// or above the layout speed, and quicker still while the rubber band pushes it on.
		const float push = std::clamp(self.GetPace(), 0.92f, 1.22f);
		const float limit = (0.98f + 0.18f * style.Skill) * grip * push * (style.SafeAutopilot ? 0.86f : 1.0f);
		const float decel = 20.0f * (0.75f + 0.25f * style.Skill);
		float best = 1e9f;

		for (float d = 0.0f; d <= lookAhead; d += 4.0f)
		{
			TrackFrame frame;
			RoutePoint(self, track, d, 0.0f, &frame);
			const float vmax = std::max(12.0f, frame.MaxSpeed * limit);
			best = std::min(best, std::sqrt(vmax * vmax + 2.0f * decel * d));
		}

		return best;
	}

	DriveInput CpuDriver::Think(const RaceCar& self, const Track& track, std::span<const RoadObstacle> obstacles, float time, float dt, int target)
	{
		DriveInput input;

		if (self.Wrecked)
		{
			return input;
		}

		const TrackLocation& location = self.Location;
		const TrackPath& main = track.Main();
		const float speed = self.Speed();
		const glm::vec3 forward = self.Forward();
		const glm::vec3 right = self.Right();

		// --- Shortcuts: decide once per branch, forget it once past. ---
		if (location.Valid && location.Path == 0)
		{
			const int branch = track.FindBranchAhead(location.Along, 260.0f);

			if (branch > 0 && branch != decidedBranch)
			{
				decidedBranch = branch;
				plannedPath = Random() < style.ShortcutChance || RamTest() == 5 ? branch : 0;
			}

			if (decidedBranch > 0)
			{
				const float entry = main.Samples[static_cast<std::size_t>(track.GetPath(decidedBranch).EntryIndex)].Distance;

				if (Wrap(entry - location.Along, main.Length) > main.Length * 0.5f)
				{
					// Passed the entry still on the main loop.
					decidedBranch = -1;
					plannedPath = 0;
				}
			}
		}
		else if (location.Valid && location.Path > 0)
		{
			plannedPath = location.Path;
			decidedBranch = location.Path;
		}

		// --- Where across the road it wants to be. ---
		// Far enough ahead to cover the ~0.2 s the steering takes to wind on.
		const float lookAhead = std::clamp(10.0f + speed * 0.55f, 12.0f, 58.0f);
		TrackFrame aheadFrame;
		RoutePoint(self, track, lookAhead, 0.0f, &aheadFrame);
		wobbleTime += dt;
		wobble = std::sin(wobbleTime * 0.37f) * (1.0f - style.Skill) * 1.6f;
		float lateral = aheadFrame.RacingOffset * (0.55f + 0.45f * style.Skill) + laneBias * 0.5f + wobble;

		// Lining up for a planned branch: move to its side of the road early.
		if (location.Valid && location.Path == 0 && plannedPath > 0)
		{
			const TrackPath& branch = track.GetPath(plannedPath);
			const TrackSample& entrySample = main.Samples[static_cast<std::size_t>(branch.EntryIndex)];
			const float d = Wrap(entrySample.Distance - location.Along, main.Length);
			const std::size_t probe = std::min<std::size_t>(8, branch.Samples.size() - 1);
			const float side = glm::dot(branch.Samples[probe].Position - entrySample.Position, entrySample.Right) >= 0.0f ? 1.0f : -1.0f;

			if (d < 90.0f)
			{
				const float pull = 1.0f - std::clamp((d - 20.0f) / 70.0f, 0.0f, 1.0f);
				lateral = glm::mix(lateral, side * (entrySample.HalfWidth - 2.2f), pull);
			}
		}

		// --- Keep right (the traffic's own direction) when oncoming traffic is about. ---
		{
			float oncoming = 0.0f;

			for (const RoadObstacle& obstacle : obstacles)
			{
				if (obstacle.Car >= 0 || obstacle.Wrecked || glm::dot(obstacle.Forward, forward) > -0.5f)
				{
					continue;
				}

				const glm::vec3 rel = obstacle.Position - self.Position;
				const float along = glm::dot(rel, forward);

				if (along > 0.0f && along < 240.0f && std::abs(rel.y) < 6.0f)
				{
					oncoming = std::max(oncoming, 1.0f - along / 240.0f);
				}
			}

			const bool liningUp = location.Valid && location.Path == 0 && plannedPath > 0;

			if (oncoming > 0.0f && !liningUp)
			{
				const float keep = std::min(1.0f, oncoming * 2.0f) * (style.SafeAutopilot ? 1.0f : 0.8f + 0.2f * style.Skill);
				lateral = glm::mix(lateral, std::max(lateral, track.GetLaneWidth() * 0.8f), keep);
			}
		}

		// --- Traffic, wrecks and rivals ahead. ---
		float dodgeTarget = 0.0f;
		float soonest = 1e9f;
		float brakeFor = 1e9f; // Speed to drop to for something it cannot get round.
		const float myHalfWidth = self.Tuning.HalfExtents.x;

		if (attackUntil < time)
		{
			attackCar = -1;
		}

		for (const RoadObstacle& obstacle : obstacles)
		{
			if (obstacle.Car == self.Index)
			{
				continue;
			}

			const glm::vec3 rel = obstacle.Position - self.Position;
			const float along = glm::dot(rel, forward);
			const float across = glm::dot(rel, right);

			if (std::abs(rel.y) > 6.0f)
			{
				continue; // Over or under a bridge.
			}

			// Takedown attempts: a rival alongside to side-swipe, or one just ahead to ram. Racers
			// near each other go for it often (they barely ever did); the target (the player close
			// by, or the hunted car in Road Rage) most of all.
			if (!style.SafeAutopilot && obstacle.Car >= 0 && !obstacle.Wrecked && attackCar < 0)
			{
				const float want = style.Aggression * (obstacle.Car == target ? 2.5f : 1.0f);
				const bool alongside = std::abs(along) < 8.0f && std::abs(across) < 7.0f && std::abs(across) > 1.2f;
				const bool behindThem = along > 2.5f && along < 22.0f && std::abs(across) < 3.0f && glm::dot(self.Velocity - obstacle.Velocity, forward) > 1.0f;

				if ((alongside || behindThem) && Random() < want * dt * (alongside ? 4.0f : 2.5f))
				{
					attackCar = obstacle.Car;
					attackRam = !alongside;
					attackUntil = time + (alongside ? 1.3f : 2.0f);
				}
			}

			if (obstacle.Car >= 0 && obstacle.Car == attackCar)
			{
				// Steer into them: a side-swipe leans a little past their line so it lands with weight
				// (the full 1.4x overshot and ran it across the road); a ram aims dead on.
				const float lean = attackRam ? 0.0f : (across > 0.0f ? 0.9f : -0.9f);
				dodgeTarget = std::clamp(dodge + across + lean, -6.5f, 6.5f);
				soonest = 0.0f;
				continue;
			}

			const bool oncomingAhead = obstacle.Car < 0 && !obstacle.Wrecked && glm::dot(obstacle.Forward, forward) < -0.5f;

			if (along < 1.5f || along > (oncomingAhead ? 230.0f : 130.0f))
			{
				continue;
			}

			const float closing = glm::dot(self.Velocity - obstacle.Velocity, forward);

			if (closing < 0.5f && along > 6.0f)
			{
				continue;
			}

			const float t = along / std::max(closing, 0.5f);

			if (t > (oncomingAhead ? 3.4f : 3.0f))
			{
				continue;
			}

			// Its offset when we get there, and how far apart we must pass.
			const float drift = glm::dot(obstacle.Velocity - self.Velocity, right) * std::min(t, 1.5f);
			// Relative to the line before dodging (we are already `dodge` across from it), so a
			// dodge in progress is not counted as half done and undone.
			const float offset = across + drift + dodge;
			const bool headOn = glm::dot(obstacle.Forward, forward) < -0.5f && !obstacle.Wrecked;
			const float need = myHalfWidth + obstacle.HalfWidth + (style.SafeAutopilot ? 1.4f : 0.8f) + (headOn ? 0.6f : 0.0f);

			if (std::abs(offset) >= need)
			{
				continue;
			}

			if (t < soonest)
			{
				soonest = t;
				// Pass on the side with more road.
				// Room either side of the undodged line.
				const float roomRight = aheadFrame.HalfWidth - (location.Valid ? location.Lateral : 0.0f) - myHalfWidth + dodge;
				const float roomLeft = aheadFrame.HalfWidth + (location.Valid ? location.Lateral : 0.0f) - myHalfWidth - dodge;
				const float goLeft = -(need - offset);	// Move left so it passes on our right.
				const float goRight = need + offset;	// Move right.
				const bool preferLeft = offset > 0.0f;
				float shift = preferLeft ? goLeft : goRight;

				if (preferLeft && -goLeft > roomLeft && goRight < roomRight)
				{
					shift = goRight;
				}
				else if (!preferLeft && goRight > roomRight && -goLeft < roomLeft)
				{
					shift = goLeft;
				}

				dodgeTarget = shift;

				// Nowhere to go: slow down behind it.
				if ((shift < 0.0f && -shift > roomLeft + 0.5f) || (shift > 0.0f && shift > roomRight + 0.5f))
				{
					brakeFor = std::min(brakeFor, std::max(0.0f, glm::dot(obstacle.Velocity, forward)) + (obstacle.Wrecked ? 0.0f : 2.0f));
				}
			}
		}

		dodge = Approach(dodge, dodgeTarget, dt * (soonest < 1e8f ? 14.0f : 5.0f));
		lateral += dodge;

		// --- Steering: pure pursuit on the aim point. ---
		aim = RoutePoint(self, track, lookAhead, lateral, nullptr);
		const glm::vec3 toAim = aim - self.Position;
		const float aimForward = glm::dot(toAim, forward);
		const float aimRight = glm::dot(toAim, right);
		const float alpha = std::atan2(aimRight, std::max(aimForward, 0.1f));
		const float lookDistance = std::max(glm::length(toAim), 4.0f);
		const float wantYaw = 2.0f * std::max(speed, 6.0f) * std::sin(alpha) / lookDistance;
		float steer = wantYaw / std::max(self.FullLockYaw(), 0.25f);
		steer -= self.SlipAngle * 0.6f; // Catch slides.
		// Close to a wall and heading into it: turn back toward the middle, and ease off.
		float edgeBrake = 1e9f;

		if (location.Valid && self.Grounded && speed > 10.0f)
		{
			const TrackPath& path = track.GetPath(location.Path);
			const TrackSample& sample = path.Samples[static_cast<std::size_t>(location.Index)];
			const float edge = sample.HalfWidth - std::abs(location.Lateral) - myHalfWidth;
			const float outward = location.Lateral >= 0.0f ? 1.0f : -1.0f;
			const glm::vec3 travel = speed > 1.0f ? self.Velocity / speed : forward;
			const float into = glm::dot(travel, sample.Right) * outward; // sin of the angle toward the wall.

			if (edge < 3.0f && into > 0.04f)
			{
				const float urgency = std::clamp((3.0f - edge) / 3.0f + into * 3.0f, 0.0f, 1.0f);
				// Enough lock to come parallel, not full lock (which overshot into the far wall).
				steer = glm::mix(steer, -outward * std::clamp(into * 5.0f, 0.25f, 1.0f), urgency);

				if (into > 0.12f && edge < 2.0f)
				{
					edgeBrake = speed * 0.85f;
				}
			}
		}

		// Heading limiter: never point further off the road's direction than the speed allows,
		// so a knock or an over-correction cannot swing it across into the far barrier.
		if (location.Valid && self.Grounded && speed > 12.0f && !self.Drifting)
		{
			const TrackSample& sample = track.GetPath(location.Path).Samples[static_cast<std::size_t>(location.Index)];
			const float headingError = std::atan2(glm::dot(forward, sample.Right), glm::dot(forward, sample.Forward)); // + pointing right.
			const float maxAngle = glm::mix(0.6f, 0.22f, std::clamp(speed / 60.0f, 0.0f, 1.0f));
			const float over = std::abs(headingError) - maxAngle;

			if (over > 0.0f && std::abs(headingError) < 1.6f)
			{
				const float back = headingError > 0.0f ? -1.0f : 1.0f;
				steer = glm::mix(steer, back, std::clamp(over / 0.2f, 0.0f, 1.0f));
			}
		}

		input.Steer = std::clamp(steer, -1.0f, 1.0f);

		// --- Speed. ---
		const float horizon = speed * speed / 40.0f + 30.0f;
		targetSpeed = std::min({ CornerSpeed(self, track, std::min(horizon, 220.0f)), brakeFor, edgeBrake });

		if (aimForward < 0.0f)
		{
			targetSpeed = std::min(targetSpeed, 14.0f); // Facing the wrong way: turn round slowly.
		}

		if (speed < targetSpeed - 1.0f)
		{
			input.Throttle = 1.0f;
		}
		else if (speed > targetSpeed + 3.0f)
		{
			input.Throttle = 0.0f;
			input.Brake = std::clamp((speed - targetSpeed) / 8.0f, 0.2f, 1.0f);

			// A hard stab while turning would throw it into a drift: keep the brakes gentle unless it must.
			if (std::abs(input.Steer) > 0.3f && speed < targetSpeed + 12.0f)
			{
				input.Brake = std::min(input.Brake, 0.45f);
			}
		}
		else
		{
			input.Throttle = 0.4f;
		}

		// --- Boost on the straights. ---
		boostHold = std::max(0.0f, boostHold - dt);
		const float boostSpeed = self.Tuning.BoostSpeed * self.GetPace();

		if (self.Grounded && self.Boost > 0.2f && std::abs(input.Steer) < 0.35f && input.Brake < 0.05f)
		{
			const float clear = CornerSpeed(self, track, 140.0f);

			if (clear > boostSpeed * 0.95f && (boostHold > 0.0f || Random() < dt * (1.5f + 3.0f * style.Skill)))
			{
				input.Boost = true;
				boostHold = std::max(boostHold, 0.8f);
			}
		}

		if (boostHold > 0.0f && self.Boosting && input.Brake < 0.05f)
		{
			input.Boost = true;
		}

		// Going for someone: foot down (and boost into a ram) instead of cruising onto their line.
		// (Never through a corner it has to brake for.)
		if (attackCar >= 0 && attackUntil >= time && speed < targetSpeed + 6.0f)
		{
			input.Throttle = 1.0f;
			input.Brake = 0.0f;
			input.Boost = input.Boost || (attackRam && self.Boost > 0.05f);
		}

		// --- Unstick: back out, turned away. ---
		if (self.StuckTime > 0.8f && reverseUntil < time)
		{
			reverseUntil = time + 1.2f;
			reverseSteer = alpha > 0.0f ? -1.0f : 1.0f;
		}

		if (reverseUntil > time)
		{
			input.Throttle = 0.0f;
			input.Brake = 1.0f;
			input.Boost = false;
			input.Steer = reverseSteer;
		}

		// In the air: hold it straight.
		if (!self.Grounded)
		{
			input.Steer *= 0.2f;
			input.Throttle = 1.0f;
			input.Brake = 0.0f;
		}

		return input;
	}

} // namespace Game::Racing
