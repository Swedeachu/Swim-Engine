#include "Game/ManCat/ManCatAutopilot.h"

#include "Game/ManCat/ManCatGame.h"

#include "Engine/Logging/Log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Game::ManCat
{

	namespace
	{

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

		float Wrap(float angle)
		{
			return std::atan2(std::sin(angle), std::cos(angle));
		}

	} // namespace

	void Autopilot::Aim(ManCatGame& game, Controls& controls, const glm::vec3& direction) const
	{
		// The stick, camera relative, pointing along `direction`.
		const glm::vec3 flat(direction.x, 0.0f, direction.z);
		const float length = glm::length(flat);

		if (length < 1e-3f)
		{
			controls.Move = glm::vec2(0.0f);
			return;
		}

		const glm::vec3 d = flat / length;
		controls.Move = { glm::dot(d, Right(game.cameraYaw)), glm::dot(d, Forward(game.cameraYaw)) };
	}

	int Autopilot::PickArena(const ManCatGame& game) const
	{
		// The nearest one not yet cleared; once all are, the nearest other than the last.
		int best = -1;
		float bestDistance = 1e9f;

		for (int pass = 0; pass < 2 && best < 0; ++pass)
		{
			for (std::size_t a = 0; a < game.city->Arenas.size(); ++a)
			{
				if (int(a) == lastFought || (pass == 0 && game.clearedOnce[a]))
				{
					continue;
				}

				const float d = glm::length(game.city->Arenas[a].Centre - game.player.Position);

				if (d < bestDistance)
				{
					bestDistance = d;
					best = int(a);
				}
			}
		}

		return best;
	}

	void Autopilot::Drive(ManCatGame& game, Controls& controls, float realDt)
	{
		// The autopilot owns the controls (the camera still follows the mouse, for watching).
		const glm::vec2 look = controls.Look;
		const bool help = controls.Help;
		const bool vision = controls.CatVision;
		controls = Controls{};
		controls.Look = look;
		controls.Help = help;
		controls.CatVision = vision;
		time += realDt;
		gadgetClock -= realDt;

		const Player& p = game.player;

		if (p.Mode == PlayerMode::Dead)
		{
			return;
		}

		if (p.Health < lastHealth - 0.5f)
		{
			++hitsTaken;
		}

		lastHealth = p.Health;
		const bool fighting = game.activeArena >= 0 && game.arenas[std::size_t(game.activeArena)] == ArenaState::Active && game.InFight();

		if (wasFighting && !fighting && game.activeArena < 0)
		{
			// A fight just ended: one line of statistics for checking the flow.
			if (Engine::Logging::GetDebugLevel() >= 2)
			{
				char line[256];
				std::snprintf(line, sizeof(line),
					"ManCat autopilot: arena %d %s, best combo %d, hits %d, counters %d (pressed %d), crits %d, specials %d, gadgets %d, "
					"hits taken %d, health %.0f, attacks begun %d, wound up %d, fight %.1fs",
					lastFought, lastFought >= 0 && game.arenas[std::size_t(lastFought)] == ArenaState::Cleared ? "cleared" : "left", stats[0], stats[1], stats[2], counters, stats[3], stats[4], stats[5], hitsTaken, p.Health, approaches, windups, fightTime);
				Engine::Logging::Write(Engine::Logging::Level::Debug, line);
			}

			counters = 0;
			missedCounters = 0;
			approaches = 0;
			windups = 0;
			fightTime = 0.0f;
			hitsTaken = 0;
			destination = -1;
		}

		wasFighting = fighting;

		if (fighting)
		{
			// The fight's own tallies, kept as they stand (the game resets them when it ends).
			stats = { p.BestCombo, p.FightHits, p.FightCounters, p.FightCrits, p.FightSpecials, p.FightGadgets };
			lastFought = game.activeArena;
			fightTime += realDt;

			// How many attacks start, and how many reach the swing (the rest were interrupted).
			seenStates.resize(game.enemies.size(), std::uint8_t(EnemyState::Waiting));

			for (std::size_t i = 0; i < game.enemies.size(); ++i)
			{
				const EnemyState now = game.enemies[i].State;

				if (std::uint8_t(now) != seenStates[i])
				{
					approaches += now == EnemyState::Approach || now == EnemyState::FetchChair ? 1 : 0;
					windups += now == EnemyState::Windup || now == EnemyState::ChairWindup ? 1 : 0;
					seenStates[i] = std::uint8_t(now);
				}
			}
			Fight(game, controls, realDt);
		}
		else
		{
			Travel(game, controls, realDt);
		}
	}

	void Autopilot::Travel(ManCatGame& game, Controls& controls, float realDt)
	{
		const Player& p = game.player;

		if (destination < 0 || (destination < int(game.arenas.size()) && game.arenas[std::size_t(destination)] == ArenaState::Cleared &&
								   game.clearedOnce[std::size_t(destination)] && destination == lastFought))
		{
			destination = PickArena(game);
		}

		if (destination < 0)
		{
			return;
		}

		const Arena& arena = game.city->Arenas[std::size_t(destination)];
		const glm::vec3 to = arena.Centre - p.Position;
		const glm::vec3 flat(to.x, 0.0f, to.z);
		const float distance = glm::length(flat);
		const float above = arena.Centre.y - p.Position.y;
		glm::vec3 heading = distance > 0.01f ? flat / distance : Forward(p.Yaw);

		// A detour after getting stuck: swing off to one side for a while.
		if (detour > 0.0f)
		{
			detour -= realDt;
			const float side = std::fmod(time, 20.0f) < 10.0f ? 1.0f : -1.0f;
			heading = glm::normalize(heading + Right(YawOf(heading)) * side * 1.4f);
		}

		// Turn the camera toward the way ahead (pitched up while hunting for a ledge).
		const float wantYaw = YawOf(heading);
		game.cameraYaw += Wrap(wantYaw - game.cameraYaw) * std::min(1.0f, realDt * 3.0f);
		const bool wantLedge = above > 2.5f || stuckClock > 1.0f || (distance > 70.0f && p.Mode == PlayerMode::Ground);
		const float wantPitch = wantLedge ? 0.32f : -0.12f;
		game.cameraPitch += (wantPitch - game.cameraPitch) * std::min(1.0f, realDt * 3.0f);
		Aim(game, controls, heading);

		// Progress check in every free mode (a glide that keeps folding against a tower counts as stuck).
		if (p.Mode != PlayerMode::Grapple && p.Mode != PlayerMode::Climb && p.Mode != PlayerMode::Perch)
		{
			progressClock += realDt;

			if (progressClock > 1.0f)
			{
				const float moved = glm::length(glm::vec2(p.Position.x - lastPosition.x, p.Position.z - lastPosition.z));
				stuckClock = moved < 2.0f ? stuckClock + progressClock : 0.0f;
				lastPosition = p.Position;
				progressClock = 0.0f;
			}
		}

		// Stuck against a wall in the air: grapple up over it when a ledge shows above.
		if ((p.Mode == PlayerMode::Air || p.Mode == PlayerMode::Glide) && stuckClock > 0.9f && game.ledge && game.ledge->Point.y > p.Position.y + 1.0f)
		{
			controls.Grapple = true;
			stuckClock = 0.0f;
		}

		switch (p.Mode)
		{
		case PlayerMode::Perch:
			controls.Jump = true;
			break;
		case PlayerMode::Ground:
		case PlayerMode::Slide:
		{
			controls.Run = distance > 6.0f;

			// Grapple up to a ledge on the way (or over whatever is in the way).
			if (wantLedge && game.ledge)
			{
				const glm::vec3 toLedge = game.ledge->Point - p.Position;
				const glm::vec3 flatLedge(toLedge.x, 0.0f, toLedge.z);

				if (glm::length(flatLedge) > 2.0f && glm::dot(glm::normalize(flatLedge), heading) > (above > 2.5f ? -0.1f : 0.5f) && toLedge.y > 1.5f)
				{
					controls.Grapple = true;
					stuckClock = 0.0f;
				}
			}

			if (stuckClock > 3.5f)
			{
				detour = 3.0f;
				stuckClock = 0.0f;
				controls.Jump = true;
			}

			break;
		}
		case PlayerMode::Grapple:
			// Boost off the top when the destination is still a way off.
			controls.DoubleJump = distance > 25.0f && p.GrappleTime > 0.25f && !p.Boost;
			break;
		case PlayerMode::Air:
			controls.JumpHeld = distance > 12.0f && stuckClock < 0.9f;
			break;
		case PlayerMode::Glide:
		{
			// Glide on; dive bomb when high over a far target, pull up after; drop in when near.
			const float height = p.Position.y - arena.Centre.y;
			// Folding the wings is a tap now: drop in when near (or stuck against a wall).
			controls.Jump = (distance < 14.0f + height * 0.6f || stuckClock >= 0.9f) && p.AirTime > 0.5f;
			controls.Dive = height > 25.0f && distance > 60.0f && std::fmod(time, 5.0f) < 1.6f;
			// The stick's forward share pitches the nose: hold a cruise, ease down when high and close.
			controls.Move.y = height > 12.0f && distance < 70.0f ? 0.35f : 0.0f;
			controls.PitchStick = true;

			if (game.ledge && distance > 40.0f && height < 6.0f)
			{
				const glm::vec3 toLedge = game.ledge->Point - p.Position;

				if (glm::dot(glm::normalize(glm::vec3(toLedge.x, 0.0f, toLedge.z) + 1e-4f), heading) > 0.6f && toLedge.y > 0.0f)
				{
					controls.Grapple = true; // Grapple again mid glide to keep height.
				}
			}

			break;
		}
		default:
			break;
		}
	}

	void Autopilot::Fight(ManCatGame& game, Controls& controls, float realDt)
	{
		const Player& p = game.player;
		const glm::vec3 me = p.Position;
		auto& enemies = game.enemies;

		// Frame the brawl: the camera turns to keep the crowd ahead.
		{
			glm::vec3 centre(0.0f);
			int count = 0;

			for (const Enemy& e : enemies)
			{
				if (e.Arena == game.activeArena && e.Alive())
				{
					centre += e.Position;
					++count;
				}
			}

			if (count > 0)
			{
				const glm::vec3 to = centre / float(count) - me;

				if (glm::length(glm::vec2(to.x, to.z)) > 0.5f)
				{
					game.cameraYaw += Wrap(YawOf(to) - game.cameraYaw) * std::min(1.0f, realDt * 1.2f);
				}
			}

			game.cameraPitch += (-0.3f - game.cameraPitch) * std::min(1.0f, realDt * 2.0f);
		}

		const bool canAct = p.Mode == PlayerMode::Ground || p.Mode == PlayerMode::Fight;

		if (!canAct || p.Kind == Player::Move::Hurt)
		{
			return;
		}

		// 1. Counter every signal (a human-like beat after it shows, never late).
		bool threat = false;

		for (const Enemy& e : enemies)
		{
			if ((e.State == EnemyState::Windup || e.State == EnemyState::Attack || e.State == EnemyState::ChairWindup) && glm::length(e.Position - me) < 8.0f)
			{
				threat = true;
				break;
			}
		}

		for (const Chair& chair : game.chairs)
		{
			if (chair.Status == Chair::State::Thrown && glm::length(chair.Velocity) > 5.0f && glm::length(chair.Position - me) < 9.0f)
			{
				threat = true;
			}
		}

		const bool countering = p.Mode == PlayerMode::Fight && p.Kind == Player::Move::Counter && !p.Landed;

		if (threat && !countering)
		{
			if (counterSeen < 0.0f)
			{
				counterSeen = time;
			}

			if (time - counterSeen > 0.12f && p.Lockout <= 0.0f)
			{
				controls.Counter = true;
				++counters;
				counterSeen = -1.0f;
				return;
			}
		}
		else if (!threat)
		{
			counterSeen = -1.0f;
		}

		// Mid-move before the hit lands: wait for the impact (the next press is buffered then).
		const bool moving = p.Mode == PlayerMode::Fight && (!p.Landed || p.MoveTime < p.MoveImpact + 0.06f);

		if (moving && p.Kind != Player::Move::Evade)
		{
			return;
		}

		// 2. Specials when the meter is up.
		int standingNear = 0;
		int downNear = 0;
		int nearestNinja = -1;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& e = enemies[i];
			const float d = glm::length(e.Position - me);

			if (e.Standing() && d < 14.0f)
			{
				++standingNear;

				if (e.Kind == Look::Ninja && d < 3.5f && e.State != EnemyState::Stunned && e.State != EnemyState::Stagger &&
					e.State != EnemyState::Frozen)
				{
					nearestNinja = int(i);
				}
			}
			else if (e.Alive() && d < 14.0f)
			{
				++downNear;
			}
		}

		if (p.Meter >= 12 && standingNear >= 3)
		{
			controls.Special = 4;
			return;
		}

		if (p.Meter >= 8 && standingNear >= 4)
		{
			controls.Special = 2;
			return;
		}

		if (p.Meter >= 6 && standingNear >= 3)
		{
			int close = 0;

			for (const Enemy& e : enemies)
			{
				close += e.Standing() && glm::length(e.Position - me) < 3.6f ? 1 : 0;
			}

			if (close >= 2)
			{
				controls.Special = 3;
				return;
			}
		}

		if (p.Meter >= 5 && standingNear >= 1 && std::fmod(time, 7.0f) < 0.5f)
		{
			controls.Special = 1;
			return;
		}

		// 3. Gadgets now and then: zap a bat thug, claw a far one, freeze a cluster.
		if (gadgetClock <= 0.0f && standingNear > 0)
		{
			gadgetClock = 3.5f + float((rng = rng * 1664525u + 1013904223u) >> 28) * 0.2f;
			int far = -1;
			int bat = -1;

			for (std::size_t i = 0; i < enemies.size(); ++i)
			{
				const Enemy& e = enemies[i];
				const float d = glm::length(e.Position - me);

				if (e.Standing() && d > 6.0f && d < 18.0f)
				{
					far = int(i);
				}

				if (e.Standing() && e.Armed && e.Kind == Look::BatThug && d < 14.0f)
				{
					bat = int(i);
				}
			}

			const int pick = int(rng >> 29) % 5;
			int gadget = 0;

			if (bat >= 0 && p.Cooldown[4] <= 0.0f && pick < 2)
			{
				gadget = 4;
				Aim(game, controls, enemies[std::size_t(bat)].Position - me);
			}
			else if (far >= 0 && p.Cooldown[2] <= 0.0f && pick == 2)
			{
				gadget = 2;
				Aim(game, controls, enemies[std::size_t(far)].Position - me);
			}
			else if (standingNear >= 3 && p.Cooldown[5] <= 0.0f && pick == 3)
			{
				gadget = 5;
			}
			else if (p.Cooldown[1] <= 0.0f)
			{
				gadget = 1;
			}

			if (gadget > 0)
			{
				controls.QuickGadget = gadget;
				return;
			}
		}

		// 4. Ninjas: cape stun first, then beat them down.
		if (nearestNinja >= 0)
		{
			Aim(game, controls, enemies[std::size_t(nearestNinja)].Position - me);
			controls.Stun = true;
			return;
		}

		// 5. Strike: the stick at the nearest standing thug (the body on the floor when none
		// stands close: a ground takedown); critical strikes on the beat.
		int target = -1;
		float best = 1e9f;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& e = enemies[i];

			if (!e.Standing())
			{
				continue;
			}

			// Prefer whoever is free to be hit (not mid-get-up), then the closest.
			const bool committed = e.State == EnemyState::Approach || e.State == EnemyState::Windup || e.State == EnemyState::ChairWindup;
			const float d = glm::length(e.Position - me) + (e.State == EnemyState::Stunned ? -1.5f : 0.0f) + (committed ? 5.0f : 0.0f); // Leave attackers to the counter.

			if (d < best)
			{
				best = d;
				target = int(i);
			}
		}

		if (target >= 0)
		{
			Aim(game, controls, enemies[std::size_t(target)].Position - me);

			// Out of strike reach: close in first (a strike into thin air breaks the combo).
			if (glm::length(enemies[std::size_t(target)].Position - me) > (p.Freeflow ? 11.0f : 7.5f))
			{
				controls.Run = true;
				return;
			}
		}
		else
		{
			const int body = game.NearestEnemy(me, 12.0f, false);

			if (body < 0)
			{
				return;
			}

			Aim(game, controls, enemies[std::size_t(body)].Position - me);

			if (glm::length(enemies[std::size_t(body)].Position - me) > 3.0f)
			{
				controls.Run = true; // Walk over to it first.
				return;
			}
		}

		strikeClock -= realDt;

		if (strikeClock > 0.0f)
		{
			return;
		}

		const float sinceImpact = p.CritOpen >= 0.0f ? game.realTime - p.CritOpen : 99.0f;

		if (p.Combo > 0 && sinceImpact < 0.08f)
		{
			return; // Wait for the crit window to open.
		}

		const bool crit = p.Combo > 0 && sinceImpact >= 0.08f && sinceImpact < 0.26f && ((rng = rng * 1664525u + 1013904223u) >> 30) != 0;

		if (crit)
		{
			controls.Crit = true;
		}
		else
		{
			controls.Strike = true;
		}

		strikeClock = 0.05f;
		(void)lastPress;
		(void)missedCounters;
	}

} // namespace Game::ManCat
