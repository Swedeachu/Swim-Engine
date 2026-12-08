#include "Game/ManCat/ManCatGame.h"
#include "Game/ManCat/ManCatPause.h"

#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

// The hero's movement: running and sliding through the streets, vaulting and climbing,
// the grapnel to any ledge with a boost off the top, gliding and dive bombing, the storm
// at the edge of the world, dying and getting up on a rooftop again. Every big movement
// lands with a sound, a shake and a push of the screen (speed blur at the edges, a kick of
// the field of view), so traversal feels as heavy as a punch.
namespace Game::ManCat
{

	namespace
	{

		constexpr float Gravity = 22.0f;
		constexpr float JogSpeed = 5.4f;
		constexpr float SprintSpeed = 10.5f;
		constexpr float JumpSpeed = 7.4f;
		constexpr float Radius = 0.38f;
		constexpr float Height = 1.8f;
		constexpr float ReelSpeed = 26.0f;
		constexpr float GlideSpeed = 13.0f;
		constexpr float DiveTopSpeed = 36.0f;
		// Gliding: the cruise angle (a gentle descent), gravity along the path and the drag that
		// settles the speed (cruise at GlideSpeed, a dive near DiveTopSpeed).
		constexpr float GlideCruise = -0.12f;
		constexpr float GlideGravity = 17.0f;
		constexpr float GlideDrag = GlideGravity * 0.1197f / (GlideSpeed * GlideSpeed);

		glm::vec3 Forward(float yaw)
		{
			return { -std::sin(yaw), 0.0f, -std::cos(yaw) };
		}

		glm::vec3 Right(float yaw)
		{
			return { std::cos(yaw), 0.0f, -std::sin(yaw) };
		}

		float YawOf(const glm::vec3& direction)
		{
			return std::atan2(-direction.x, -direction.z);
		}

		float TurnToward(float yaw, float target, float maxStep)
		{
			float delta = target - yaw;
			delta = std::atan2(std::sin(delta), std::cos(delta));
			return yaw + std::clamp(delta, -maxStep, maxStep);
		}

		glm::quat AlongZ(const glm::vec3& direction)
		{
			const glm::vec3 z(0.0f, 0.0f, 1.0f);
			const float c = glm::dot(z, direction);

			if (c < -0.9999f)
			{
				return glm::angleAxis(3.14159265f, glm::vec3(0.0f, 1.0f, 0.0f));
			}

			const glm::vec3 axis = glm::cross(z, direction);
			return glm::normalize(glm::quat(1.0f + c, axis.x, axis.y, axis.z));
		}

		float Smooth(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		void PlaceSkin(Engine::Scene& scene, entt::entity entity, const glm::mat4& world, const Palette& palette, std::uint64_t revision)
		{
			auto& registry = scene.GetRegistry();

			if (entity == entt::null || !registry.valid(entity))
			{
				return;
			}

			if (auto* transform = registry.try_get<Engine::Transform>(entity))
			{
				transform->SetPosition(glm::vec3(world[3]));
				transform->SetRotation(glm::quat_cast(glm::mat3(world)));
			}

			if (auto* skin = registry.try_get<Engine::SkinnedMeshRenderer>(entity))
			{
				skin->Palette = palette;
				skin->PoseRevision = revision;
			}
		}

	} // namespace

	void ManCatGame::Kick(float zoom, float fov, float aberration, float shakeAmount)
	{
		const float effects = GetSettings().Effects;
		zoomKick = std::min(1.0f, zoomKick + zoom * effects);
		fovKick = std::min(18.0f, fovKick + fov * effects);
		aberrationKick = std::min(1.0f, aberrationKick + aberration * effects);
		Shake(shakeAmount);
	}

	void ManCatGame::Flash(const glm::vec3& colour, float amount)
	{
		amount *= GetSettings().Effects;

		if (amount >= flash)
		{
			flashColour = colour;
		}

		flash = std::min(1.0f, std::max(flash, amount));
	}

	glm::vec3 ManCatGame::MoveDirection(const Controls& input) const
	{
		const glm::vec3 direction = Forward(cameraYaw) * input.Move.y + Right(cameraYaw) * input.Move.x;
		const float length = glm::length(direction);
		return length > 1.0f ? direction / length : direction;
	}

	bool ManCatGame::InFight() const
	{
		if (player.Mode == PlayerMode::Fight)
		{
			return true;
		}

		if (activeArena < 0 || arenas[std::size_t(activeArena)] != ArenaState::Active)
		{
			return false;
		}

		const Arena& arena = city->Arenas[std::size_t(activeArena)];
		return glm::length(glm::vec2(player.Position.x - arena.Centre.x, player.Position.z - arena.Centre.z)) < arena.Radius + 10.0f &&
			std::abs(player.Position.y - arena.Centre.y) < 6.0f;
	}

	void ManCatGame::UpdatePlayer(float dt, float realDt, const Controls& input)
	{
		for (float& cooldown : player.Cooldown)
		{
			cooldown = std::max(0.0f, cooldown - dt);
		}

		player.Invulnerable = std::max(0.0f, player.Invulnerable - dt);
		player.Lockout = std::max(0.0f, player.Lockout - realDt);
		gustCooldown = std::max(0.0f, gustCooldown - realDt);

		// The juice decays in wall time, so a slow-motion finisher holds its punch.
		zoomKick = std::max(0.0f, zoomKick - realDt * 2.2f);
		fovKick = std::max(0.0f, fovKick - realDt * 14.0f);
		aberrationKick = std::max(0.0f, aberrationKick - realDt * 3.0f);
		flash = std::max(0.0f, flash - realDt * 3.5f);
		swoop = std::max(0.0f, swoop - realDt * 1.5f);

		if (player.Mode == PlayerMode::Dead)
		{
			player.DeadTime += realDt;
			UpdateRagdoll(player, dt);
			UpdateCape(dt, false);
			rumble = 0.0f;

			if (player.DeadTime > 4.0f)
			{
				RespawnPlayer();
			}

			return;
		}

		if (!InFight() && player.Health < 100.0f)
		{
			player.Health = std::min(100.0f, player.Health + 9.0f * dt);
		}

		// The grapnel sight: the ledge nearest the crosshair, a few times a second.
		ledgeSearch -= dt;
		const bool canGrapple = player.Mode != PlayerMode::Fight && player.Mode != PlayerMode::Climb && !player.Aiming &&
			(player.Mode != PlayerMode::Grapple || player.GrappleTime > 0.35f);

		if (canGrapple && ledgeSearch <= 0.0f)
		{
			ledgeSearch = 0.1f;
			const glm::vec3 aim(-std::sin(cameraYaw) * std::cos(cameraPitch + 0.12f), std::sin(cameraPitch + 0.12f),
				-std::cos(cameraYaw) * std::cos(cameraPitch + 0.12f));
			ledge = FindLedge(*city, cameraEye, glm::normalize(aim), player.Position + glm::vec3(0.0f, 1.2f, 0.0f), 0.3f, 70.0f);
		}
		else if (!canGrapple)
		{
			ledge.reset();
		}

		if (input.Grapple && canGrapple && ledge)
		{
			StartGrapple(*ledge);
		}

		if (player.Mode != PlayerMode::Fight)
		{
			UpdateTraversal(dt, input);
		}

		// The storm wall: no further out than this, whatever the hero is doing.
		const glm::vec2 flat(player.Position.x, player.Position.z);
		const float out = glm::length(flat);

		if (out > BarrierRadius - 12.0f)
		{
			const glm::vec3 inward = glm::vec3(-flat.x, 0.0f, -flat.y) / out;
			const float depth = std::clamp((out - (BarrierRadius - 12.0f)) / 12.0f, 0.0f, 1.5f);
			const float along = glm::dot(player.Velocity, -inward);

			if (along > 0.0f)
			{
				player.Velocity += inward * along * std::min(1.0f, dt * (2.5f + 5.0f * depth)) * 2.0f;
			}

			player.Velocity += inward * 14.0f * depth * dt;

			if (player.Mode == PlayerMode::Glide)
			{
				player.Velocity.y += 9.0f * depth * dt; // Lifted and thrown back.
				player.Yaw = TurnToward(player.Yaw, YawOf(inward), dt * (1.2f + 2.0f * depth));
			}

			if (gustCooldown <= 0.0f)
			{
				gustCooldown = 4.0f;
				sounds.Play("gust", 1.0f);
				sounds.Play("cape_flap", 0.9f);
				Kick(0.6f, 6.0f, 0.5f, 0.45f);
				Flash(glm::vec3(0.55f, 0.65f, 0.8f), 0.18f);
				Message("THE STORM TURNS YOU BACK", 2.5f);
			}

			if (out > BarrierRadius + 6.0f)
			{
				// Never past the wall.
				player.Position.x = -inward.x * (BarrierRadius + 6.0f);
				player.Position.z = -inward.z * (BarrierRadius + 6.0f);
			}
		}

		// The harbour: a splash, and back to a rooftop.
		if (player.Position.y < SeaLevel - 0.6f && player.Mode != PlayerMode::Grapple)
		{
			sounds.PlayAt("splash", player.Position, 1.0f);
			Spark(glm::vec3(player.Position.x, SeaLevel, player.Position.z), glm::vec3(0.6f, 0.7f, 0.8f), 40, 9.0f);
			Shake(0.3f);
			Message("BACK TO THE ROOFTOPS", 2.0f);
			player.Respawn = city->Start;
			float best = 1e9f;

			for (const Perch& perch : city->Perches)
			{
				const float d = glm::length(glm::vec2(perch.Position.x - player.Position.x, perch.Position.z - player.Position.z));

				if (d < best)
				{
					best = d;
					player.Respawn = perch;
				}
			}

			RespawnPlayer();
			return;
		}

		// A steady rumble at speed: the reel, the dive.
		const float speed = glm::length(player.Velocity);
		speedFeel += (std::clamp((speed - 9.0f) / 26.0f, 0.0f, 1.0f) - speedFeel) * std::min(1.0f, realDt * 5.0f);
		float wantedRumble = 0.0f;

		if (player.Mode == PlayerMode::Grapple && player.GrappleTime > 0.18f)
		{
			wantedRumble = 0.22f + (player.Boost ? 0.2f : 0.0f);
		}
		else if (player.Mode == PlayerMode::Glide)
		{
			wantedRumble = 0.06f + 0.32f * player.Dive + 0.2f * swoop;
		}
		else if (player.Mode == PlayerMode::Slide)
		{
			wantedRumble = 0.12f;
		}

		rumble += (wantedRumble - rumble) * std::min(1.0f, realDt * 8.0f);
		UpdateLean(dt, realDt);
		UpdatePlayerPose(dt);
		UpdateCape(dt, false);
		UpdateRope();
	}

	void ManCatGame::StartGrapple(const LedgeHit& target)
	{
		const bool chain = player.Mode == PlayerMode::Grapple || player.Mode == PlayerMode::Glide;
		player.Mode = PlayerMode::Grapple;
		player.GrappleHeld = 0.0f;
		player.AutoGlide = false;
		player.GrappleClimb = false;
		player.GrapplePoint = target.Point;
		player.GrappleOutward = target.Outward;
		player.GrappleTime = 0.0f;
		player.GrappleBlocked = 0.0f;
		player.Boost = false;
		player.Dive = 0.0f;
		player.Aiming = false;
		ropeEnd = JointWorld(player, HandR);
		ropeShow = 1.0f;
		clawTarget = -1;
		const glm::vec3 to = target.Point - player.Position;

		if (!chain)
		{
			player.Yaw = YawOf(glm::vec3(to.x, 0.0f, to.z)); // In the air the body swings round as it is pulled.
		}

		PlayClip(player, ClipId::Fire, 1.6f);
		sounds.PlayAt("grapple_fire", player.Position, 0.6f);
		Kick(chain ? 0.2f : 0.12f, 3.0f, 0.15f, 0.12f);
		ledge.reset();
	}

	void ManCatGame::Land()
	{
		const float fall = -player.Velocity.y;
		const glm::vec3 flat(player.Velocity.x, 0.0f, player.Velocity.z);
		const bool dived = player.Mode == PlayerMode::Glide && player.Dive > 0.4f;
		player.Mode = PlayerMode::Ground;
		player.AirTime = 0.0f;
		player.Rolled = false;
		player.BounceTarget = -1;
		player.WallRuns = 0;
		player.WallLast = glm::vec3(0.0f);
		player.Dive = 0.0f;
		player.Velocity.y = 0.0f;
		player.Velocity = flat * (fall > 16.0f ? 0.35f : 0.8f);

		sounds.PlayAt("land", player.Position, std::clamp(0.35f + fall / 20.0f, 0.0f, 1.0f));
		Spark(player.Position + glm::vec3(0.0f, 0.05f, 0.0f), glm::vec3(0.55f, 0.62f, 0.7f), int(std::clamp(fall * 1.5f, 6.0f, 50.0f)), 3.0f + fall * 0.2f);
		Dust(player.Position, std::clamp((fall - 4.0f) / 12.0f, 0.0f, 1.5f) + (dived ? 0.8f : 0.0f));

		if (fall > 15.0f || dived)
		{
			// A hero landing: the puddles burst, the street shakes.
			Kick(0.35f, 5.0f, 0.3f, std::clamp(fall / 40.0f, 0.25f, 0.7f));
			sounds.PlayAt("bodyfall", player.Position, 0.6f);
			PlayClip(player, ClipId::GroundPound, 1.4f);

			// Dropping out of a dive bomb onto thugs knocks them flat.
			if (dived)
			{
				for (std::size_t i = 0; i < enemies.size(); ++i)
				{
					Enemy& enemy = enemies[i];

					if (enemy.Standing() && glm::length(enemy.Position - player.Position) < 3.4f)
					{
						glm::vec3 away = enemy.Position - player.Position;
						away.y = 0.0f;
						away = glm::length(away) > 0.01f ? glm::normalize(away) : Forward(player.Yaw);
						KnockDown(int(i), away, 9.0f, false);
						AddCombo(1, 1);
						sounds.PlayAt("kick", enemy.Position, 1.0f);
						HitStop(0.06f);
					}
				}
			}
		}
	}

	void ManCatGame::UpdateTraversal(float dt, const Controls& input)
	{
		Player& p = player;
		const glm::vec3 wish = MoveDirection(input);
		const float wishLength = glm::length(wish);
		glm::vec3 wall(0.0f);

		const auto ground = [&](const glm::vec3& at) { return GroundAt(*city, at.x, at.z, at.y + 0.05f); };

		// What a wall in front offers: its top, if the hero can get onto it.
		const auto wallTop = [&](const glm::vec3& normal) -> float
		{
			const glm::vec3 probe = p.Position - normal * (Radius + 0.35f);
			return GroundAt(*city, probe.x, probe.z, p.Position.y + 2.6f, 0.0f);
		};

		const auto startClimb = [&](float top, const glm::vec3& normal, float seconds)
		{
			p.Mode = PlayerMode::Climb;
			p.ClimbFrom = p.Position;
			p.ClimbTo = glm::vec3(p.Position.x, top, p.Position.z) - normal * (Radius + 0.45f);
			p.ClimbTime = 0.0f;
			p.MoveLength = seconds;
			p.Velocity = glm::vec3(0.0f);
			p.Yaw = YawOf(-normal);
			PlayClip(p, ClipId::Flip, 1.8f);
			sounds.PlayAt("whoosh", p.Position, 0.6f);
		};

		// The cape opens into wings: the flight starts along the way the hero is already moving.
		const auto openGlide = [&]()
		{
			p.Mode = PlayerMode::Glide;
			p.Bank = 0.0f;
			p.GlideOpen = 0.0f;
			p.AutoGlide = false;
			const float flat = glm::length(glm::vec2(p.Velocity.x, p.Velocity.z));
			p.FlightPath = std::clamp(std::atan2(p.Velocity.y, std::max(flat, 1.0f)), -1.1f, 0.35f);
			p.Dive = std::clamp((GlideCruise - p.FlightPath) / 0.9f, 0.0f, 1.0f);
			p.Velocity += Forward(p.Yaw) * 3.0f;
			p.PitchRate += 1.2f; // The wings catch the air: the body flares up.
			sounds.PlayAt("glide_open", p.Position, 1.0f);
			sounds.PlayAt("cape_flap", p.Position, 0.9f);
			Kick(0.2f, 4.0f, 0.1f, 0.18f);
			flapTimer = 0.4f;
		};

		// The grapnel boost: thrown high over the edge, the wings open at the top of the climb.
		const auto launch = [&](const glm::vec3& outward)
		{
			glm::vec3 away(-outward.x, 0.0f, -outward.z);
			away = glm::length(away) > 0.01f ? glm::normalize(away) : Forward(p.Yaw);
			p.Mode = PlayerMode::Air;
			p.Yaw = YawOf(away);
			p.Velocity = away * 4.0f + glm::vec3(0.0f, 27.0f, 0.0f);
			p.AirTime = 0.0f;
			p.AutoGlide = true;
			p.Rolled = true;
			p.Boost = false;
			p.PitchRate -= 3.0f;
			swoop = 1.0f;
			ropeShow = 0.0f;
			sounds.PlayAt("whoosh", p.Position, 1.0f);
			pending.push_back({ "cape_flap", 0.12f, 1.0f, p.Position, true });
			Kick(0.9f, 14.0f, 0.8f, 0.55f);
			Flash(glm::vec3(0.8f, 0.88f, 1.0f), 0.22f);
		};

		// Into a wall in the air, fast enough: the feet find it and he runs. A glancing hit runs
		// along it, a head on one runs straight up it. Not the same wall twice in one jump, and
		// three at most before the feet touch ground again.
		const auto startWallRun = [&](const glm::vec3& normal) -> bool
		{
			const glm::vec3 flatVelocity(p.Velocity.x, 0.0f, p.Velocity.z);
			const float speed = glm::length(flatVelocity);

			if (speed < 4.5f || p.Velocity.y < -16.0f || p.WallRuns >= 4 || glm::dot(normal, p.WallLast) > 0.7f)
			{
				return false;
			}

			// Room above to run: a short wall is a ledge to climb instead.
			if (wallTop(normal) - p.Position.y < 2.5f)
			{
				return false;
			}

			const glm::vec3 along = flatVelocity - normal * glm::dot(flatVelocity, normal);
			const float alongSpeed = glm::length(along);
			p.WallUp = alongSpeed < speed * 0.45f;
			p.WallNormal = normal;
			p.WallLast = normal;
			p.WallTime = 0.0f;
			++p.WallRuns;
			p.Mode = PlayerMode::WallRun;
			p.AutoGlide = false;
			p.Dive = 0.0f;

			if (p.WallUp)
			{
				// Straight up: the speed he hit it with carries him a storey or two.
				p.Velocity = glm::vec3(0.0f, std::clamp(speed * 0.7f + std::max(p.Velocity.y, 0.0f), 9.0f, 17.0f), 0.0f);
				p.Yaw = YawOf(-normal);
			}
			else
			{
				const glm::vec3 run = along / alongSpeed;
				p.Velocity = run * std::clamp(speed, 9.0f, 20.0f) + glm::vec3(0.0f, std::clamp(p.Velocity.y + 4.0f, 2.5f, 7.0f), 0.0f);
				p.Yaw = YawOf(run);
			}

			sounds.PlayAt("land", p.Position, 0.5f);
			sounds.PlayAt("cape_flap", p.Position, 0.6f);
			Spark(p.Position + glm::vec3(0.0f, 0.4f, 0.0f) - normal * Radius, glm::vec3(0.6f, 0.65f, 0.7f), 14, 3.0f);
			Kick(0.2f, 5.0f, 0.12f, 0.12f);
			return true;
		};

		switch (p.Mode)
		{
		case PlayerMode::Perch:
		{
			p.Velocity = glm::vec3(0.0f);

			if (input.Jump || input.Slide || wishLength > 0.4f)
			{
				// A swan dive off the gargoyle.
				const glm::vec3 heading = wishLength > 0.2f ? wish / wishLength : Forward(p.Yaw);
				p.Yaw = YawOf(heading);
				p.Velocity = heading * 6.0f + glm::vec3(0.0f, 4.5f, 0.0f);
				p.Mode = PlayerMode::Air;
				p.AirTime = 0.0f;
				sounds.PlayAt("whoosh", p.Position, 0.8f);
				sounds.PlayAt("cape_flap", p.Position, 0.7f);
			}

			break;
		}
		case PlayerMode::Ground:
		{
			// He runs the way he faces (no moonwalking): the facing turns toward the stick at a
			// rate that narrows with speed (tight at a jog, wide arcs flat out), tight turns
			// bleed speed, and a turn back the way he came is a plant: brake hard, pivot on the
			// spot, push off the other way.
			const float target = (input.Run ? SprintSpeed : JogSpeed) * std::min(1.0f, wishLength);
			glm::vec3 flat(p.Velocity.x, 0.0f, p.Velocity.z);
			float speed = glm::length(flat);
			const float fastness = std::clamp(speed / SprintSpeed, 0.0f, 1.0f);

			if (wishLength > 0.05f)
			{
				float gap = YawOf(wish) - p.Yaw;
				gap = std::atan2(std::sin(gap), std::cos(gap));

				if (!p.Pivoting && std::abs(gap) > 2.1f && speed > 4.5f)
				{
					p.Pivoting = true;
					sounds.PlayAt("land", p.Position, 0.25f); // The plant.
				}

				if (p.Pivoting && (std::abs(gap) < 0.6f || speed < 0.5f && std::abs(gap) < 1.2f))
				{
					p.Pivoting = false;
				}

				float most = glm::mix(13.0f, 6.0f, fastness);
				float wantSpeed = target * glm::mix(1.0f, 0.5f, std::clamp((std::abs(gap) - 0.5f) / 1.3f, 0.0f, 1.0f));
				// Off the mark fast (a jog in a couple of steps), then on up to a sprint.
				float rate = wantSpeed > speed ? (speed < JogSpeed ? 46.0f : (input.Run ? 30.0f : 34.0f)) : 26.0f;

				if (p.Pivoting)
				{
					// The plant: the speed goes into the ground, he swings round once it has.
					wantSpeed = 0.0f;
					rate = 42.0f;
					most = speed < 3.0f ? 18.0f : 3.0f;
				}

				p.TurnRate += (std::clamp(gap * 14.0f, -most, most) - p.TurnRate) * std::min(1.0f, dt * 18.0f);
				p.Yaw += std::abs(p.TurnRate * dt) > std::abs(gap) ? gap : p.TurnRate * dt;
				speed += std::clamp(wantSpeed - speed, -rate * dt, rate * dt);
				p.Brake = std::max(0.0f, p.Brake - dt * 5.0f);
			}
			else
			{
				// Stopping: two quick steps' worth of braking, the body leaning back into it.
				p.TurnRate = 0.0f;
				p.Pivoting = false;

				if (speed > 2.5f)
				{
					p.Brake = std::min(1.0f, p.Brake + dt * 8.0f);
				}

				speed = std::max(0.0f, speed - (18.0f + 10.0f * fastness) * dt);
				p.Brake = speed < 0.3f ? std::max(0.0f, p.Brake - dt * 3.0f) : p.Brake;
			}

			// Along the facing (with a moment of slide while planting).
			const glm::vec3 along = Forward(p.Yaw) * speed;
			flat = p.Pivoting ? glm::normalize(flat + glm::vec3(1e-4f)) * speed : glm::mix(flat, along, std::min(1.0f, dt * 20.0f));

			if (glm::length(flat) > speed + 1e-3f)
			{
				flat = glm::normalize(flat) * speed;
			}

			p.Velocity = glm::vec3(flat.x, 0.0f, flat.z);

			if (input.Jump)
			{
				p.Velocity.y = JumpSpeed + (speed > 8.0f ? 1.2f : 0.0f);
				p.Rolled = false;
				p.Mode = PlayerMode::Air;
				p.AirTime = 0.0f;
				sounds.PlayAt("whoosh", p.Position, 0.5f);
				break;
			}

			if (input.Slide && speed > 3.5f)
			{
				p.Mode = PlayerMode::Slide;
				p.SlideTime = 1.15f;
				p.Velocity = glm::normalize(flat) * std::max(speed * 1.45f, 16.5f);
				sounds.PlayAt("whoosh", p.Position, 0.9f);
				sounds.PlayAt("land", p.Position, 0.4f);
				Spark(p.Position + glm::vec3(0.0f, 0.05f, 0.0f), glm::vec3(0.6f, 0.68f, 0.75f), 24, 5.0f);
				Kick(0.25f, 5.0f, 0.15f, 0.15f);
				break;
			}

			p.Position += p.Velocity * dt;

			if (PushOut(*city, p.Position, Radius, Height, &wall) && wishLength > 0.3f && glm::dot(wish, -wall) > 0.5f)
			{
				// Vault what is waist high, climb what is in reach while running.
				const float top = wallTop(wall);
				const float rise = top - p.Position.y;

				if (rise > 0.35f && rise < 1.35f)
				{
					startClimb(top, wall, 0.32f);
					break;
				}

				if (input.Run && rise >= 1.35f && rise < 2.5f)
				{
					startClimb(top, wall, 0.55f);
					break;
				}
			}

			const float floor = ground(p.Position);

			if (floor < p.Position.y - 0.45f)
			{
				// Ran off an edge: keep the momentum, glide if Space is still down.
				p.Mode = PlayerMode::Air;
				p.AirTime = 0.0f;
			}
			else
			{
				p.Position.y = floor;
			}

			break;
		}
		case PlayerMode::Slide:
		{
			p.SlideTime -= dt;
			glm::vec3 flat(p.Velocity.x, 0.0f, p.Velocity.z);
			const float speed = glm::length(flat);
			flat *= std::max(0.0f, 1.0f - dt * 0.95f);
			p.Velocity = flat;
			p.Position += p.Velocity * dt;
			PushOut(*city, p.Position, Radius, 1.0f, &wall);
			p.Position.y = std::max(ground(p.Position), p.Position.y - 0.4f);

			// The slide kick: anyone in the way goes down.
			const glm::vec3 heading = speed > 0.1f ? flat / speed : Forward(p.Yaw);

			for (std::size_t i = 0; i < enemies.size(); ++i)
			{
				Enemy& enemy = enemies[i];
				const glm::vec3 to = enemy.Position - p.Position;

				if (enemy.Standing() && glm::length(to) < 2.3f && glm::dot(glm::normalize(glm::vec3(to.x, 0.0f, to.z) + 1e-4f), heading) > 0.2f)
				{
					KnockDown(int(i), heading + glm::vec3(0.0f, 0.6f, 0.0f), 10.0f, false);
					AddCombo(1, 1);
					sounds.PlayAt("kick", enemy.Position, 1.0f);
					HitStop(0.05f);
					Shake(0.25f);
				}
			}

			if (input.Jump)
			{
				p.Velocity.y = JumpSpeed;
				p.Mode = PlayerMode::Air;
				p.AirTime = 0.0f;
			}
			else if (p.SlideTime <= 0.0f || speed < 4.0f)
			{
				p.Mode = PlayerMode::Ground;
			}

			break;
		}
		case PlayerMode::Air:
		{
			p.AirTime += dt;

			// The flying takedown: homing on his chest, feet first, until it lands.
			if (p.BounceTarget >= 0)
			{
				p.BounceTime += dt;
				const bool valid = p.BounceTarget < int(enemies.size()) && enemies[std::size_t(p.BounceTarget)].Alive();

				if (!valid || p.BounceTime > 1.3f)
				{
					p.BounceTarget = -1;
				}
				else
				{
					const glm::vec3 chest = JointWorld(enemies[std::size_t(p.BounceTarget)], Chest);
					const glm::vec3 body = p.Position + glm::vec3(0.0f, 1.0f, 0.0f);
					const glm::vec3 to = chest - body;
					const float distance = glm::length(to);
					const float speed = std::max(glm::length(p.Velocity), 16.0f);
					p.Velocity += (to / std::max(distance, 1e-3f) * speed - p.Velocity) * std::min(1.0f, dt * 9.0f);
					p.Yaw = TurnToward(p.Yaw, YawOf(glm::vec3(to.x, 0.0f, to.z)), dt * 12.0f);
					p.Position += p.Velocity * dt;
					PushOut(*city, p.Position, Radius, Height, &wall);

					if (distance < 1.3f)
					{
						LandBounce();
					}

					break;
				}
			}

			p.Velocity.y -= Gravity * dt;
			p.Velocity.y = std::max(p.Velocity.y, -45.0f);
			glm::vec3 flat(p.Velocity.x, 0.0f, p.Velocity.z);
			flat += wish * 9.0f * dt;
			const float limit = std::max(SprintSpeed, glm::length(glm::vec3(p.Velocity.x, 0.0f, p.Velocity.z)));

			if (glm::length(flat) > limit)
			{
				flat = glm::normalize(flat) * limit;
			}

			p.Velocity.x = flat.x;
			p.Velocity.z = flat.z;

			if (wishLength > 0.1f)
			{
				p.Yaw = TurnToward(p.Yaw, YawOf(wish), dt * 4.0f);
			}

			// After a grapnel boost: as the climb slows he noses over, the climb's momentum
			// bending forward along his heading, and the wings open into a fast glide already
			// flying level (no stop at the top, no snap).
			if (p.AutoGlide && p.Velocity.y < 19.0f)
			{
				// Sooner and harder than a ballistic arc: the climb is bent forward into flight in
				// about half a second, the wings opening while he is still rising.
				const glm::vec3 ahead = Forward(p.Yaw);
				glm::vec3 level(p.Velocity.x, 0.0f, p.Velocity.z);
				const float along = glm::dot(level, ahead);
				level += ahead * std::max(0.0f, std::min(48.0f * dt, 22.0f - along));
				p.Velocity.x = level.x;
				p.Velocity.z = level.z;
				p.Velocity.y -= 16.0f * dt; // Bending the climb over.

				if (p.Velocity.y < 6.0f)
				{
					p.FlightPath = std::atan2(p.Velocity.y, std::max(glm::length(level), 1.0f));
					openGlide();
					p.PitchRate -= 1.2f; // No flare: he is already flying.
					p.GlideOpen = 0.6f;
					Kick(0.3f, 7.0f, 0.25f, 0.2f);
					break;
				}
			}

			// Open the cape: hold jump while falling, or press it again, but only with real air
			// under him (a drop, a ledge): over flat ground a second tap is a dodge roll instead.
			const float drop = p.Position.y - ground(p.Position + glm::vec3(0.0f, 0.5f, 0.0f));
			const bool open = (input.JumpHeld && p.AirTime > 0.22f && p.Velocity.y < 1.5f) || (input.Jump && p.AirTime > 0.1f);

			if (open && drop > 3.2f)
			{
				openGlide();
				break;
			}

			if (input.Jump && p.AirTime > 0.05f && !p.Rolled && drop <= 3.2f)
			{
				// The dodge roll: a long low leap forward, tucking through a flip.
				const glm::vec3 heading = wishLength > 0.2f ? wish / wishLength : Forward(p.Yaw);
				const float flatSpeed = glm::length(glm::vec2(p.Velocity.x, p.Velocity.z));
				p.Yaw = YawOf(heading);
				p.Velocity = heading * std::max(flatSpeed, 13.0f) + glm::vec3(0.0f, 5.5f, 0.0f);
				p.Rolled = true;
				PlayClip(p, ClipId::Flip, 1.5f);
				sounds.PlayAt("whoosh", p.Position, 0.8f);
				sounds.PlayAt("cape_flap", p.Position, 0.6f);
				Kick(0.25f, 6.0f, 0.15f, 0.1f);
			}

			p.Position += p.Velocity * dt;

			if (PushOut(*city, p.Position, Radius, Height, &wall))
			{
				// Catch a ledge just above.
				const float top = wallTop(wall);
				const float rise = top - p.Position.y;

				if (p.Velocity.y < 4.0f && rise > 0.3f && rise < 2.4f && glm::dot(wish, -wall) > 0.2f)
				{
					startClimb(top, wall, 0.45f);
					break;
				}

				// Or run on it: jumped into it, or still heading for it.
				if (p.AirTime > 0.08f && !p.AutoGlide && (glm::dot(wish, -wall) > 0.1f || wishLength < 0.1f) && startWallRun(wall))
				{
					break;
				}
			}

			const float floor = ground(p.Position + glm::vec3(0.0f, 0.5f, 0.0f));

			if (p.Position.y <= floor && p.Velocity.y <= 0.0f)
			{
				p.Position.y = floor;
				p.AutoGlide = false;
				Land();
			}

			break;
		}
		case PlayerMode::Glide:
		{
			// Flight, not a slow fall: forward on the stick drops the nose, back pulls it up, Shift
			// tucks the wings into a steep dive bomb. Speed comes from height (diving gains it,
			// climbing spends it, drag settles it at a gentle glide), and with too little speed the
			// nose will not stay up. The body follows the flight path, so a dive is head first.
			p.AirTime += dt;
			p.GlideOpen = std::min(1.0f, p.GlideOpen + dt / 0.45f);
			const bool diving = input.Dive;
			const float before = p.Dive;
			float speed = glm::length(p.Velocity);
			const glm::vec3 heading = Forward(p.Yaw);
			// Steer toward the stick, or (mouse and keyboard, no keys) where the camera looks.
			const glm::vec3 cameraAhead = Forward(cameraYaw);
			const bool steerByCamera = wishLength <= 0.15f && !input.PitchStick;
			const glm::vec3 wishDir = wishLength > 0.15f ? wish / wishLength : (steerByCamera ? cameraAhead : heading);
			const float along = glm::dot(wishDir, heading);
			// Pitch: where the camera looks (look up to climb, down to dive), or the stick's
			// forward / back on a gamepad.
			float wanted = GlideCruise;

			if (diving)
			{
				wanted = -1.2f;
			}
			else if (input.PitchStick)
			{
				const float pitchInput = std::clamp(input.Move.y, -1.0f, 1.0f);
				wanted = GlideCruise - (pitchInput > 0.0f ? 0.6f : 0.7f) * pitchInput;
			}
			else
			{
				// The camera rides a little above the hero looking down; that is level flight.
				const float look = std::clamp(cameraPitch + 0.22f, -1.0f, 0.85f);
				wanted = GlideCruise + look * (look > 0.0f ? 1.0f : 1.25f);
			}

			const float lift = std::clamp((speed - 7.0f) / 15.0f, 0.0f, 1.0f);
			wanted = std::min(wanted, GlideCruise + 0.75f * lift);
			const float rate = diving ? 2.4f : (wanted > p.FlightPath ? 1.25f : 1.9f);
			p.FlightPath += std::clamp(wanted - p.FlightPath, -rate * dt, rate * dt);
			speed += (-GlideGravity * std::sin(p.FlightPath) - GlideDrag * speed * speed) * dt;
			speed = std::clamp(speed, 4.0f, DiveTopSpeed + 6.0f);
			p.Dive = std::clamp((GlideCruise - p.FlightPath) / 0.9f, 0.0f, 1.0f);

			if (p.Dive >= 0.3f && before < 0.3f)
			{
				// Tuck the wings: the dive bomb begins.
				sounds.PlayAt("whoosh", p.Position, 1.0f);
				sounds.PlayAt("cape_flap", p.Position, 0.8f);
				Kick(0.3f, 6.0f, 0.2f, 0.2f);
			}

			if (before > 0.55f && p.Dive <= 0.55f && speed > 20.0f && swoop <= 0.0f)
			{
				// Pulling out of a fast dive: the speed swings into a climb.
				swoop = 1.0f;
				sounds.PlayAt("cape_flap", p.Position, 1.0f);
				sounds.PlayAt("whoosh", p.Position, 1.0f);
				Kick(0.55f, 9.0f, 0.4f, 0.35f);
			}

			// Steer: toward the stick (camera relative), never round to pull back; bank into it.
			float turn = 0.0f;

			if ((wishLength > 0.15f || steerByCamera) && along > -0.6f)
			{
				float delta = YawOf(wishDir) - p.Yaw;
				delta = std::atan2(std::sin(delta), std::cos(delta));
				turn = std::clamp(delta * 1.4f, -1.0f, 1.0f);
			}

			p.Yaw += turn * dt * (1.8f - 0.7f * p.Dive);
			p.Bank += (turn - p.Bank) * std::min(1.0f, dt * 4.5f);

			// The new velocity along the flight path; the first moments blend the fall into it.
			const glm::vec3 forward = Forward(p.Yaw);
			const glm::vec3 flight = forward * (speed * std::cos(p.FlightPath)) + glm::vec3(0.0f, speed * std::sin(p.FlightPath), 0.0f);
			p.Velocity += (flight - p.Velocity) * std::min(1.0f, dt * (2.5f + 12.0f * p.GlideOpen));

			// The cape snaps in the wind now and then.
			flapTimer -= dt;

			if (flapTimer <= 0.0f)
			{
				flapTimer = 0.9f + 0.6f * std::uniform_real_distribution<float>(0.0f, 1.0f)(random) - 0.4f * p.Dive;
				sounds.PlayAt("cape_flap", p.Position, 0.3f + 0.4f * p.Dive);
			}

			p.Position += p.Velocity * dt;

			if (PushOut(*city, p.Position, Radius, Height, &wall))
			{
				const float top = wallTop(wall);
				const float rise = top - p.Position.y;

				if (rise > 0.0f && rise < 2.0f)
				{
					startClimb(top, wall, 0.4f);
					break;
				}

				// Into a wall at speed: the feet take it and he runs.
				if (startWallRun(wall))
				{
					break;
				}

				// Too slow: the wings fold.
				sounds.PlayAt("bodyfall", p.Position, 0.6f);
				Shake(0.3f);
				p.Mode = PlayerMode::Air;
				p.Velocity = wall * 3.0f + glm::vec3(0.0f, -2.0f, 0.0f);
				p.AirTime = -0.6f; // No reopening the wings against the wall straight away.
				p.Yaw = YawOf(wall);
				p.AutoGlide = false;
				break;
			}

			// Tap jump again to fold the wings and drop.
			if (input.Jump && p.AirTime > 0.35f)
			{
				p.Mode = PlayerMode::Air;
				p.AirTime = -0.4f;
				p.AutoGlide = false;
				sounds.PlayAt("cape_flap", p.Position, 0.5f);
				break;
			}

			const float floor = ground(p.Position + glm::vec3(0.0f, 0.5f, 0.0f));

			if (p.Position.y <= floor)
			{
				p.Position.y = floor;
				Land();
			}

			break;
		}
		case PlayerMode::Grapple:
		{
			p.GrappleTime += dt;
			p.GrappleHeld = input.GrappleHeld ? p.GrappleHeld + dt : -1.0f;
			const glm::vec3 arrive = p.GrapplePoint + p.GrappleOutward * 0.45f - glm::vec3(0.0f, 1.25f, 0.0f);
			const glm::vec3 to = arrive - p.Position;
			const float distance = glm::length(to);

			// Arm the boost: hold the grapple button, or tap / double tap jump on the way up.
			if (!p.Boost && p.GrappleTime > 0.05f && (input.DoubleJump || input.Jump || p.GrappleHeld > 0.3f))
			{
				p.Boost = true;
				// The winch kicks in: a rising whine, a hard shove and the edges streaking.
				sounds.Play("grapple_boost", 0.9f);
				Kick(0.7f, 10.0f, 0.6f, 0.4f);
				Flash(glm::vec3(0.75f, 0.85f, 1.0f), 0.15f);
			}

			if (p.GrappleTime < 0.18f)
			{
				// The line flies out first; the hero's momentum carries on a moment.
				p.Velocity *= std::max(0.0f, 1.0f - dt * 4.0f);
				p.Velocity.y -= Gravity * 0.5f * dt;
				p.Position += p.Velocity * dt;
				PushOut(*city, p.Position, Radius, Height, &wall);
				break;
			}

			// Pulled, not carried on a rail: the line's pull steers the velocity, so momentum
			// swings the hero round into the line and the body leans along it.
			const float reel = (p.Boost ? 1.35f : 1.0f) * ReelSpeed * Smooth((p.GrappleTime - 0.18f) / 0.4f);
			const glm::vec3 dir = distance > 0.01f ? to / distance : glm::vec3(0.0f, 1.0f, 0.0f);
			const glm::vec3 desired = dir * std::max(reel, 5.0f);
			p.Velocity += (desired - p.Velocity) * std::min(1.0f, dt * (4.0f + 6.0f * Smooth((p.GrappleTime - 0.18f) / 0.5f)));
			p.Velocity.y -= Gravity * 0.25f * (1.0f - Smooth((p.GrappleTime - 0.18f) / 0.6f)) * dt;
			const glm::vec3 travel(p.Velocity.x, 0.0f, p.Velocity.z);
			const float facing = glm::length(travel) > 2.0f ? YawOf(travel) : YawOf(glm::vec3(-p.GrappleOutward.x, 0.0f, -p.GrappleOutward.z));
			p.Yaw = TurnToward(p.Yaw, facing, dt * 7.0f);
			const float step = glm::length(p.Velocity) * dt;

			// Held up too long (something in the way after all): let go rather than pass through.
			if (p.GrappleTime > 6.0f || p.GrappleBlocked > 0.45f)
			{
				p.Mode = PlayerMode::Air;
				p.AirTime = 0.2f;
				p.Rolled = false;
				p.Velocity *= 0.3f;
				ropeShow = 0.0f;
				sounds.PlayAt("cape_flap", p.Position, 0.5f);
				break;
			}

			if (distance <= std::max(step * 1.2f, 0.45f) || (distance < 2.0f && glm::dot(p.Velocity, to) < 0.0f))
			{
				p.Position = arrive;
				ropeShow = 0.0f;

				if (p.Boost)
				{
					launch(p.GrappleOutward);
				}
				else
				{
					// Pull up and over the edge (tap jump in the first moments to launch anyway).
					startClimb(p.GrapplePoint.y, p.GrappleOutward, 0.42f);
					p.GrappleClimb = true;
					Kick(0.15f, 3.0f, 0.1f, 0.15f);
				}

				break;
			}

			p.Position += p.Velocity * dt;

			// Solid all the way: a swing into something slides off it instead of through it. A
			// low wall in the way is climbed over and the pull goes on; a high one stops him.
			if (PushOut(*city, p.Position, Radius, Height, &wall))
			{
				const float into = glm::dot(p.Velocity, wall);

				if (into < 0.0f)
				{
					p.Velocity -= wall * into;
				}

				if (glm::dot(wall, p.GrappleOutward) < 0.7f || p.Position.y > p.GrapplePoint.y)
				{
					const float top = wallTop(wall);

					if (top - p.Position.y > 0.0f && top - p.Position.y < 1.2f)
					{
						p.Position.y = top + 0.05f; // Up over the lip, still on the line.
					}
					else
					{
						p.GrappleBlocked += dt;
					}
				}
			}
			else
			{
				p.GrappleBlocked = std::max(0.0f, p.GrappleBlocked - dt);
			}

			break;
		}
		case PlayerMode::WallRun:
		{
			p.WallTime += dt;
			const glm::vec3 n = p.WallNormal;
			const float limit = p.WallUp ? 0.9f : 1.5f;

			// Kick off: out from the wall and up, still carrying the run; holding jump after
			// opens the wings.
			if ((input.Jump || input.DoubleJump) && p.WallTime > 0.08f)
			{
				const glm::vec3 run(p.Velocity.x, 0.0f, p.Velocity.z);
				const glm::vec3 steer = wishLength > 0.2f ? wish / wishLength : glm::vec3(0.0f);
				glm::vec3 out = n * (p.WallUp ? 10.0f : 7.5f) + run * 0.85f;

				if (glm::dot(steer, n) > 0.0f)
				{
					out += steer * 4.0f; // The stick picks the way off.
				}

				p.Velocity = out + glm::vec3(0.0f, p.WallUp ? 9.0f + std::max(p.Velocity.y, 0.0f) * 0.4f : 10.5f, 0.0f);
				p.Mode = PlayerMode::Air;
				p.AirTime = 0.12f;
				p.Rolled = true;
				p.Yaw = YawOf(glm::vec3(p.Velocity.x, 0.0f, p.Velocity.z));
				PlayClip(p, ClipId::Flip, p.WallUp ? 1.4f : 1.8f); // A back flip off it.
				sounds.PlayAt("whoosh", p.Position, 1.0f);
				sounds.PlayAt("cape_flap", p.Position, 0.8f);
				Spark(p.Position - n * Radius + glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.6f, 0.65f, 0.7f), 18, 4.0f);
				Kick(0.45f, 9.0f, 0.3f, 0.25f);

				// A thug out in front of the wall: the kick off becomes a flying takedown at him.
				const glm::vec3 off(p.Velocity.x, 0.0f, p.Velocity.z);
				BeginBounce(glm::length(steer) > 0.1f ? steer : off, true);
				break;
			}

			// Gravity barely holds him while the feet keep driving; then it wins.
			const float hold = p.WallUp ? 0.85f : std::clamp(0.3f + p.WallTime * 0.8f, 0.3f, 1.0f);
			p.Velocity.y -= Gravity * hold * dt;
			p.Position += p.Velocity * dt;
			// Pressed onto the wall.
			p.Position -= n * 0.02f;
			glm::vec3 touching(0.0f);
			const bool onWall = PushOut(*city, p.Position, Radius, Height, &touching) && glm::dot(touching, n) > 0.7f;

			// Over the top: up onto it.
			const float top = wallTop(n);
			const float rise = top - p.Position.y;

			if (rise > 0.0f && rise < 1.6f)
			{
				startClimb(top, n, 0.35f);
				break;
			}

			const float floor = ground(p.Position + glm::vec3(0.0f, 0.5f, 0.0f));

			if (p.Position.y <= floor && p.Velocity.y <= 0.0f)
			{
				p.Position.y = floor;
				Land();
				break;
			}

			// Off the end of the wall, out of run, or sliding down: back into the air.
			if (!onWall || p.WallTime > limit || (p.WallUp && p.Velocity.y < -2.0f))
			{
				p.Mode = PlayerMode::Air;
				p.AirTime = 0.3f;
				p.Rolled = true;
				p.Velocity += n * 2.5f;

				if (p.WallUp)
				{
					p.Yaw = YawOf(n); // Turned away from the wall, ready to open the wings.
				}
			}

			break;
		}
		case PlayerMode::Climb:
		{
			p.ClimbTime += dt / std::max(0.1f, p.MoveLength);
			const float t = std::min(1.0f, p.ClimbTime);

			if (p.GrappleClimb && p.ClimbTime < 0.7f && (input.Jump || input.DoubleJump || input.GrappleHeld))
			{
				// A late boost: straight off the edge, up and into a glide.
				p.GrappleClimb = false;
				sounds.Play("grapple_boost", 0.9f);
				launch(-Forward(p.Yaw));
				break;
			}

			// Up first, then over.
			const float up = Smooth(std::min(1.0f, t * 1.6f));
			const float over = Smooth(std::max(0.0f, t * 1.5f - 0.5f));
			p.Position.y = glm::mix(p.ClimbFrom.y, p.ClimbTo.y, up) + std::sin(t * 3.14159f) * 0.25f;
			p.Position.x = glm::mix(p.ClimbFrom.x, p.ClimbTo.x, over);
			p.Position.z = glm::mix(p.ClimbFrom.z, p.ClimbTo.z, over);

			if (t >= 1.0f)
			{
				p.GrappleClimb = false;
				p.Position = p.ClimbTo;
				p.Position.y = ground(p.Position + glm::vec3(0.0f, 0.3f, 0.0f));
				p.Mode = PlayerMode::Ground;
				p.Velocity = Forward(p.Yaw) * (input.Run ? 6.0f : 2.0f);
				sounds.PlayAt("land", p.Position, 0.45f);
			}

			break;
		}
		default:
			break;
		}
	}

	bool ManCatGame::BeginBounce(const glm::vec3& heading, bool offWall)
	{
		Player& p = player;
		glm::vec3 h(heading.x, 0.0f, heading.z);
		h = glm::length(h) > 0.05f ? glm::normalize(h) : Forward(p.Yaw);
		int best = -1;
		float bestScore = 1e9f;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& e = enemies[i];

			if (!e.Standing())
			{
				continue;
			}

			const glm::vec3 to = e.Position - p.Position;
			const float flat = glm::length(glm::vec2(to.x, to.z));

			if (flat < 1.2f || flat > (offWall ? 16.0f : 13.0f) || to.y > 2.0f || to.y < -14.0f)
			{
				continue;
			}

			const float align = glm::dot(glm::vec3(to.x, 0.0f, to.z) / flat, h);

			if (align < (offWall ? 0.45f : 0.6f))
			{
				continue;
			}

			const float score = flat * 0.1f + (1.0f - align) * 6.0f;

			if (score < bestScore && LineOfSight(*city, p.Position + glm::vec3(0.0f, 1.0f, 0.0f), JointWorld(e, Chest)))
			{
				bestScore = score;
				best = int(i);
			}
		}

		if (best < 0)
		{
			return false;
		}

		Enemy& e = enemies[std::size_t(best)];
		const glm::vec3 chest = JointWorld(e, Chest);
		const glm::vec3 body = p.Position + glm::vec3(0.0f, 1.0f, 0.0f);
		const float time = std::clamp(glm::length(chest - body) / 24.0f, 0.28f, 0.7f);
		p.Mode = PlayerMode::Air;
		p.AutoGlide = false;
		p.Rolled = true;
		p.BounceTarget = best;
		p.BounceTime = 0.0f;
		p.BounceWall = offWall;
		// A ballistic leap that meets his chest in `time` (the homing trims it on the way).
		p.Velocity = (chest - body) / time + glm::vec3(0.0f, 0.5f * Gravity * time, 0.0f);
		p.Yaw = YawOf(glm::vec3(chest.x - body.x, 0.0f, chest.z - body.z));
		PlayClip(p, ClipId::FlyingKick, GetClip(ClipId::FlyingKick).Impact / time);
		// He sees it coming too late to move.
		e.State = EnemyState::Stunned;
		e.Timer = time + 0.5f;
		e.Action = ClipId::Count;
		sounds.PlayAt("whoosh", p.Position, 1.0f);
		sounds.PlayAt("cape_flap", p.Position, 0.8f);
		Kick(0.35f, 8.0f, 0.25f, 0.12f);
		return true;
	}

	void ManCatGame::LandBounce()
	{
		Player& p = player;
		const int index = p.BounceTarget;
		p.BounceTarget = -1;

		if (index < 0 || index >= int(enemies.size()))
		{
			return;
		}

		Enemy& e = enemies[std::size_t(index)];
		glm::vec3 dir(e.Position.x - p.Position.x, 0.0f, e.Position.z - p.Position.z);
		dir = glm::length(dir) > 0.05f ? glm::normalize(dir) : Forward(p.Yaw);
		// Off a wall it is a knockout; out of a plain jump, down hard (out if he has been down before).
		const bool out = p.BounceWall || e.Hits >= 1 || (e.Kind != Look::Ninja && e.Health <= 1.5f);
		KnockDown(index, dir + glm::vec3(0.0f, 0.45f, 0.0f), 15.0f, out);
		AddCombo(1, 1);
		sounds.PlayAt("kick", e.Position, 1.0f);
		sounds.PlayAt("crit", e.Position, 0.6f);
		Spark(JointWorld(e, Chest), glm::vec3(1.0f, 0.9f, 0.7f), 34, 6.0f);
		Dust(e.Position, 0.8f);
		HitStop(0.09f);
		SetSlowMotion(0.35f, 0.3f);
		Kick(0.55f, -6.0f, 0.5f, 0.45f);
		// Off him and up: a flip back, ready to chain the next one (or a wall).
		p.Velocity = -dir * 4.5f + glm::vec3(0.0f, 7.5f, 0.0f);
		p.Mode = PlayerMode::Air;
		p.AirTime = 0.15f;
		p.Rolled = false;
		p.WallRuns = 0;
		p.WallLast = glm::vec3(0.0f);
		PlayClip(p, ClipId::Flip, 1.6f);
	}

	void ManCatGame::KillPlayer(const glm::vec3& push)
	{
		if (player.Mode == PlayerMode::Dead)
		{
			return;
		}

		player.Mode = PlayerMode::Dead;
		player.DeadTime = 0.0f;
		player.Health = 0.0f;
		player.Lives = std::max(0, player.Lives - 1);
		ropeShow = 0.0f;
		clawTarget = -1;
		BreakCombo();
		StartRagdoll(player, push, 2.0f);
		sounds.PlayAt("hiss", player.Position, 1.0f);
		sounds.PlayAt("bodyfall", player.Position, 1.0f);
		SetSlowMotion(0.3f, 1.4f);
		Kick(0.5f, -8.0f, 0.8f, 0.6f);
		Flash(glm::vec3(0.6f, 0.05f, 0.03f), 0.45f);
		duck = 1.0f;
		Message(player.Lives > 0 ? "MAN CAT IS DOWN" : "THE LAST LIFE", 3.5f, true);
	}

	void ManCatGame::RespawnPlayer()
	{
		if (player.Body2)
		{
			if (auto* world = GetPhysicsWorld(); world && player.Body2->IsValid())
			{
				player.Body2->Destroy(*world);
			}

			player.Body2.reset();
		}

		if (player.Lives <= 0)
		{
			player.Lives = 9;
			Message("NINE MORE LIVES", 3.0f, true);
		}

		player.Position = player.Respawn.Position;
		player.Yaw = player.Respawn.Yaw;
		player.Velocity = glm::vec3(0.0f);
		player.Mode = PlayerMode::Perch;
		player.Pitch = player.Roll = player.PitchRate = player.RollRate = 0.0f;
		player.AutoGlide = false;
		player.Health = 100.0f;
		player.GetUpBlend = 0.0f;
		player.PoseFrozen = false;
		player.Action = ClipId::Count;
		player.Weight = 0.0f;
		player.Invulnerable = 2.0f;
		player.Aiming = false;
		cameraYaw = player.Yaw;
		cameraPitch = -0.25f;
		cameraCut = true;
		rumble = 0.0f;
		speedFeel = 0.0f;
		ropeShow = 0.0f;
		UpdatePlayerPose(0.0f);
		UpdateCape(0.0f, true);
		sounds.PlayAt("meow", player.Position, 0.8f);
	}

	void ManCatGame::UpdatePlayerPose(float dt)
	{
		Player& p = player;

		if (p.Mode == PlayerMode::Dead)
		{
			return;
		}

		const float t = p.Time;
		const float ground = glm::length(glm::vec2(p.Velocity.x, p.Velocity.z));
		Pose base;
		// Each movement state crossfades in from the last pose over its own time: the wings open
		// slowly, a landing and a slide snap in.
		const PlayerMode keyMode = p.Mode == PlayerMode::Fight ? PlayerMode::Ground : p.Mode;
		float blend = 0.18f;

		switch (keyMode)
		{
		case PlayerMode::Perch:
			blend = 0.35f;
			break;
		case PlayerMode::Glide:
			blend = 0.45f;
			break;
		case PlayerMode::Air:
			blend = 0.28f;
			break;
		case PlayerMode::Grapple:
			blend = 0.16f;
			break;
		case PlayerMode::Slide:
			blend = 0.16f; // Down into it quickly, but eased (the pose itself drops in over its first moments).
			break;
		case PlayerMode::Climb:
		case PlayerMode::WallRun:
			blend = 0.12f;
			break;
		default:
			break;
		}

		// Out of a slide the legs have a long way to come back under him: a longer crossfade.
		if (p.BaseKey == int(PlayerMode::Slide) && keyMode != PlayerMode::Slide)
		{
			blend = 0.3f;
		}

		switch (p.Mode)
		{
		case PlayerMode::Perch:
			base = PerchPose(t);
			break;
		case PlayerMode::Ground:
		case PlayerMode::Fight:
		{
			const bool guard = InFight();
			const float stride = ground <= JogSpeed ? ground / JogSpeed : 1.0f + (ground - JogSpeed) / (SprintSpeed - JogSpeed);
			// Distance matched: one stride cycle (two steps) covers a set distance for the speed,
			// so the planted foot stays put instead of skating.
			const float cycle = ground < JogSpeed ? glm::mix(1.25f, 2.3f, ground / JogSpeed) : glm::mix(2.3f, 3.6f, std::min(1.0f, (ground - JogSpeed) / (SprintSpeed - JogSpeed)));
			p.StepPhase += ground * dt / cycle * 6.2832f;
			const float moving = std::clamp((ground - 0.15f) / 1.2f, 0.0f, 1.0f);
			const float turn = std::clamp(p.LeanSpine.x, -1.0f, 1.0f) * moving;
			base = moving > 0.0f ? Lerp(IdlePose(t, guard), StridePose(p.StepPhase, std::max(0.2f, std::min(stride, 2.0f)), turn), moving) : IdlePose(t, guard);

			// The lean lives in the body, not in tipping him over his feet: into turns through the
			// hips and spine, forward into a push off, back against a stop.
			{
				Pose lean;
				const float side = std::clamp(p.LeanSpine.x, -1.0f, 1.0f);
				const float drive = std::clamp(p.LeanSpine.y, -1.0f, 1.0f);
				// Into the turn (+Z leans an upright chain to his left, and +side is a left turn),
				// the head held level against it and turned to look where he is going.
				lean.Rotation[Pelvis] = Euler(0.0f, 4.0f * side, 4.0f * side);
				lean.Rotation[Spine] = Euler(-7.0f * drive, 5.0f * side, 6.0f * side);
				lean.Rotation[Chest] = Euler(-5.0f * drive, 4.0f * side, 4.0f * side);
				lean.Rotation[Head] = Euler(6.0f * drive, 10.0f * side, -12.0f * side);
				lean.Offset = glm::vec3(-0.03f * side, -0.02f * std::abs(side), 0.0f);
				base = Add(base, lean, moving);
			}

			// Braking: the lead leg reaches out and the body sits back over it.
			if (p.Brake > 0.01f)
			{
				const Pose brake = MakePose({ { ThighL, 38, 0, -4 }, { ShinL, -18, 0, 0 }, { FootL, -14, 0, 0 }, { ThighR, -24, 0, 4 }, { ShinR, -52, 0, 0 },
												{ Spine, 12, 0, 0 }, { Chest, 6, 0, 0 }, { Head, -10, 0, 0 }, { ArmL, -24, 0, -18 }, { ForearmL, 40, 0, 0 },
												{ ArmR, 30, 0, 16 }, { ForearmR, 50, 0, 0 } },
					{ 0.0f, -0.1f, 0.06f });
				base = Lerp(base, brake, Smooth(p.Brake) * 0.85f);
			}

			// The plant of a pivot: low, the outside foot dug in, the body already turning.
			if (p.Pivoting)
			{
				const float s = p.TurnRate >= 0.0f ? 1.0f : -1.0f;
				const Pose plant = MakePose({ { ThighL, s > 0 ? 50.0f : -10.0f, 0, -10 }, { ShinL, -60, 0, 0 }, { ThighR, s > 0 ? -10.0f : 50.0f, 0, 10 },
												{ ShinR, -60, 0, 0 }, { Pelvis, 0, 25.0f * s, 0 }, { Spine, 8, 20.0f * s, -10.0f * s }, { Chest, 4, 15.0f * s, 0 },
												{ ArmL, 20, 0, -30 }, { ArmR, 20, 0, 30 }, { ForearmL, 60, 0, 0 }, { ForearmR, 60, 0, 0 } },
					{ 0.0f, -0.2f, 0.0f });
				base = Lerp(base, plant, 0.75f);
			}

			break;
		}
		case PlayerMode::Slide:
			base = SlidePose(1.0f - p.SlideTime / 1.15f);
			break;
		case PlayerMode::Air:
			base = p.AutoGlide ? LaunchPose(p.AirTime, (19.0f - p.Velocity.y) / 13.0f) : AirPose(std::clamp(p.Velocity.y / 8.0f, -1.0f, 1.0f));
			break;
		case PlayerMode::Glide:
			base = GlidePose(std::max(p.Dive, 0.0f), std::clamp(p.Bank * 0.9f, -1.0f, 1.0f), t, glm::length(p.Velocity));
			break;
		case PlayerMode::Grapple:
			base = GrapplePose(p.GrappleTime);
			break;
		case PlayerMode::Climb:
			base = AirPose(0.8f);
			break;
		case PlayerMode::WallRun:
		{
			// A fast high-kneed run on the wall; straight up it, the arms drive harder.
			const float speed = glm::length(p.Velocity);
			p.StepPhase += dt * 6.2832f * (1.6f + speed * 0.09f);
			base = StridePose(p.StepPhase, 2.0f, 0.0f);
			break;
		}
		default:
			base = IdlePose(t, false);
			break;
		}

		if (p.GetUpBlend > 0.0f)
		{
			p.GetUpBlend = std::max(0.0f, p.GetUpBlend - dt / 0.6f);
		}

		// A long freeflow leap flies in its own pose until the strike's clip takes over.
		const bool leaping = p.Mode == PlayerMode::Fight && p.Kind == Player::Move::Strike && !p.Landed && p.PendingClip != ClipId::Count;

		if (leaping)
		{
			base = LeapPose(p.MoveTime / std::max(p.MoveImpact, 0.05f));
		}

		// Feet on the ground under them whenever he stands on it.
		const bool airborneMove = p.Mode == PlayerMode::Fight &&
			(leaping || p.Kind == Player::Move::Evade || p.Kind == Player::Move::Vault || p.Kind == Player::Move::Slam);
		SenseFeet(p, (p.Mode == PlayerMode::Ground || p.Mode == PlayerMode::Fight) && !airborneMove, dt);

		// Aiming a gadget: he turns square to the crosshair and raises his right arm along it,
		// the gadget in his hand (drawn by UpdateGadgetVisuals).
		const bool countering = p.Mode == PlayerMode::Fight && p.Kind == Player::Move::Counter;
		const bool aimPose = p.Aiming && !countering &&
			(p.Mode == PlayerMode::Ground || p.Mode == PlayerMode::Fight || p.Mode == PlayerMode::Perch || p.Mode == PlayerMode::Slide);

		if (aimPose)
		{
			const glm::vec3 shoulder = JointWorld(p, ShoulderR);
			const glm::vec3 along = glm::normalize(aimPoint - shoulder + glm::vec3(0.0f, 1e-4f, 0.0f));
			p.Yaw = TurnToward(p.Yaw, YawOf(glm::vec3(aimPoint.x - p.Position.x, 0.0f, aimPoint.z - p.Position.z)), dt * 12.0f);
			p.HandLeft = false;
			p.HandTarget = shoulder + along * 0.5f;
			p.HandIk += (1.0f - p.HandIk) * std::min(1.0f, dt * 16.0f);
		}
		else if (!countering)
		{
			p.HandIk = std::max(0.0f, p.HandIk - dt * 8.0f);
		}

		// The launch is its own state (a dart straight up), snapping in fast.
		const int key = leaping ? 60 : (p.Mode == PlayerMode::Air && p.AutoGlide ? 50 : int(keyMode));
		AnimateActor(p, dt, base, InFight() ? 1.0f : 0.3f, key, key == 50 || key == 60 ? 0.1f : blend);
	}

	void ManCatGame::UpdateLean(float dt, float realDt)
	{
		(void)realDt;
		Player& p = player;
		float turned = p.Yaw - p.LastYaw;
		turned = std::atan2(std::sin(turned), std::cos(turned));
		p.LastYaw = p.Yaw;

		if (dt > 1e-5f)
		{
			p.YawRate += (std::clamp(turned / dt, -12.0f, 12.0f) - p.YawRate) * std::min(1.0f, dt * 10.0f);
		}

		// Where the body wants to lean, and how springy the lean is.
		float pitch = 0.0f;
		float roll = 0.0f;
		float stiffness = 140.0f;
		float damping = 0.8f;
		const float flat = glm::length(glm::vec2(p.Velocity.x, p.Velocity.z));

		if (dt > 1e-5f)
		{
			p.SpeedRate += (std::clamp((flat - p.LastSpeed) / dt, -40.0f, 40.0f) - p.SpeedRate) * std::min(1.0f, dt * 8.0f);
		}

		p.LastSpeed = flat;

		switch (p.Mode)
		{
		case PlayerMode::Glide:
			// Along the flight path: nose down in a dive, up as it pulls out; banked into turns.
			pitch = p.FlightPath * (0.4f + 0.6f * p.GlideOpen) + 0.06f;
			roll = std::clamp(p.Bank, -1.0f, 1.0f) * 0.95f;
			stiffness = 55.0f;
			damping = 0.65f;
			break;
		case PlayerMode::Grapple:
			if (p.GrappleTime > 0.18f && glm::length(p.Velocity) > 1.0f)
			{
				// Stretched along the line toward the hook: upright on a straight climb, flatter
				// the more level the pull; swinging round a turn tips the body over.
				const glm::vec3 d = glm::normalize(p.Velocity);
				const float rise = std::asin(std::clamp(d.y, -1.0f, 1.0f));
				pitch = std::clamp(-(1.5708f - rise) * 0.6f, -1.25f, 0.1f);
				roll = std::clamp(p.YawRate * 0.12f, -0.55f, 0.55f);
			}

			stiffness = 38.0f;
			damping = 0.4f;
			break;
		case PlayerMode::Ground:
		{
			// The body stays over its feet (the lean is in the spine, set below): only a touch of
			// forward pitch flat out.
			pitch = -0.05f * std::clamp((flat - JogSpeed) / (SprintSpeed - JogSpeed), 0.0f, 1.0f);
			// The whole body banks into a fast turn (feet out, head in), a little at a jog, more
			// flat out; it follows the eased spine lean, so a quick left-right flick never tips him.
			roll = 0.15f * std::clamp(p.LeanSpine.x, -1.0f, 1.0f) * std::clamp(flat / SprintSpeed, 0.0f, 1.0f);
			stiffness = 90.0f;
			damping = 0.85f;
			// The lean into a turn follows the sideways pull (speed times turn rate), capped and
			// eased, and none in a pivot (that is a plant, not a lean). Forward with a push
			// off, back on the brakes.
			const float sideways = p.Pivoting ? 0.0f : std::clamp(p.YawRate * flat / 28.0f, -1.0f, 1.0f);
			const float drive = std::clamp(p.SpeedRate / 22.0f, -1.0f, 1.0f) + 0.35f * std::clamp((flat - JogSpeed) / (SprintSpeed - JogSpeed), 0.0f, 1.0f);
			p.LeanSpine.x += (sideways - p.LeanSpine.x) * std::min(1.0f, dt * 7.0f);
			p.LeanSpine.y += (drive - p.LeanSpine.y) * std::min(1.0f, dt * 6.0f);
			break;
		}
		case PlayerMode::Fight:
			// Leaning into a long leap at the next thug.
			if (!p.Landed && glm::length(glm::vec2(p.LungeTo.x - p.LungeFrom.x, p.LungeTo.z - p.LungeFrom.z)) > 3.5f)
			{
				pitch = -0.3f;
			}

			stiffness = 160.0f;
			break;
		case PlayerMode::WallRun:
			if (p.WallUp)
			{
				// Running up it: the body tips into the wall.
				pitch = -0.35f;
			}
			else
			{
				// Along it: the body tips away from the wall, the feet planted on it.
				roll = glm::dot(p.WallNormal, Right(p.Yaw)) * -0.75f;
				pitch = -0.1f;
			}

			stiffness = 90.0f;
			damping = 0.7f;
			break;
		case PlayerMode::Air:
			// The launch flies upright (head first, up); the pose itself noses over.
			pitch = p.AutoGlide ? 0.0f : std::clamp(-p.Velocity.y * 0.012f, -0.25f, 0.25f);
			stiffness = 60.0f;
			damping = 0.6f;
			break;
		default:
			break;
		}

		const auto spring = [&](float& value, float& rate, float target)
		{
			rate += (stiffness * (target - value) - 2.0f * damping * std::sqrt(stiffness) * rate) * dt;
			value += rate * dt;
		};

		spring(p.Pitch, p.PitchRate, pitch);
		spring(p.Roll, p.RollRate, roll);
	}

	void ManCatGame::UpdateCape(float dt, bool teleported)
	{
		if (player.CapeEntity == entt::null)
		{
			return;
		}

		const bool glide = player.Mode == PlayerMode::Glide;
		capeGlide += ((glide ? 1.0f - 0.55f * player.Dive : 0.0f) - capeGlide) * std::min(1.0f, dt * 6.0f);
		const glm::mat4 world = ActorWorld(player);
		Cape::Motion motion;
		motion.Glide = capeGlide;
		// The air the cape feels: the storm's wind less the hero's own motion.
		motion.Wind = glm::vec3(0.6f, 0.0f, 0.8f) * 5.0f - player.Velocity;
		motion.Teleported = teleported || !cape.IsReady();
		cape.Update(dt, player.Joints, world, motion);
		cape.ComputePalette(capeSkin, world);
		PlaceSkin(*this, player.CapeEntity, world, capeSkin, player.Revision);
	}

	void ManCatGame::UpdateRope()
	{
		auto& registry = GetRegistry();

		if (rope == entt::null || !registry.valid(rope))
		{
			return;
		}

		auto* transform = registry.try_get<Engine::Transform>(rope);

		if (!transform)
		{
			return;
		}

		const bool grappling = player.Mode == PlayerMode::Grapple;
		// The claw's line shows only while it pulls; whatever happens to the thug, it lets go.
		if (clawTarget >= 0 && (clawTarget >= int(enemies.size()) || enemies[std::size_t(clawTarget)].State != EnemyState::Yanked))
		{
			clawTarget = -1;
		}

		const bool clawing = clawTarget >= 0;

		if (!grappling && !clawing)
		{
			ropeShow = 0.0f;
			transform->SetScale(glm::vec3(0.0f));

			if (claw != entt::null && registry.valid(claw))
			{
				if (auto* c = registry.try_get<Engine::Transform>(claw))
				{
					c->SetScale(glm::vec3(0.0f));
				}
			}

			return;
		}

		const glm::vec3 hand = JointWorld(player, HandR);
		const glm::vec3 goal = clawing ? JointWorld(enemies[std::size_t(clawTarget)], Chest) : player.GrapplePoint;
		// The line shoots out over the first moments, then stays taut.
		const float flight = grappling ? std::clamp(player.GrappleTime / 0.18f, 0.0f, 1.0f) : 1.0f;
		ropeEnd = glm::mix(hand, goal, flight);
		const glm::vec3 span = ropeEnd - hand;
		const float length = glm::length(span);

		if (length < 0.05f)
		{
			transform->SetScale(glm::vec3(0.0f));
			return;
		}

		const glm::vec3 direction = span / length;
		const glm::quat rotation = AlongZ(direction);
		transform->SetPosition(hand + span * 0.5f);
		transform->SetRotation(rotation);
		transform->SetScale(glm::vec3(0.022f, 0.022f, length));

		if (claw != entt::null && registry.valid(claw))
		{
			if (auto* c = registry.try_get<Engine::Transform>(claw))
			{
				c->SetPosition(ropeEnd);
				c->SetRotation(rotation);
				c->SetScale(glm::vec3(0.16f, 0.16f, 0.22f));
			}
		}
	}

} // namespace Game::ManCat
