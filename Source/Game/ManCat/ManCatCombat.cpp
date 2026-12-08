#include "Game/ManCat/ManCatGame.h"

#include "Game/SandboxContent.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Features/Outline.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

// Freeflow combat. Every strike lunges to the enemy the stick points at and lands on the
// clip's impact frame with a hit stop, a spark and a punch of sound; keep the rhythm and the
// combo climbs, the moves speed up and the special moves light up. Thugs circle and take
// turns, a signal flashes over each one about to swing (counter it), bat thugs swing hard,
// ninjas block and riposte, and anyone near a chair may throw it (counter that too). The
// gadgets interrupt, stun, freeze and shock.
namespace Game::ManCat
{

	namespace
	{

		constexpr float Pi = 3.14159265f;
		constexpr int MaxGels = 3; // Charges of explosive gel out at once.

		glm::vec3 Forward(float yaw)
		{
			return { -std::sin(yaw), 0.0f, -std::cos(yaw) };
		}

		// The actor's right hand side.
		glm::vec3 Right(float yaw)
		{
			return { std::cos(yaw), 0.0f, -std::sin(yaw) };
		}

		float YawOf(const glm::vec3& direction)
		{
			return std::atan2(-direction.x, -direction.z);
		}

		glm::vec3 Flat(const glm::vec3& v)
		{
			return { v.x, 0.0f, v.z };
		}

		glm::vec3 FlatDirection(const glm::vec3& v, const glm::vec3& fallback)
		{
			const glm::vec3 f = Flat(v);
			const float l = glm::length(f);
			return l > 1e-3f ? f / l : fallback;
		}

		float TurnToward(float yaw, float target, float maxStep)
		{
			float delta = target - yaw;
			delta = std::atan2(std::sin(delta), std::cos(delta));
			return yaw + std::clamp(delta, -maxStep, maxStep);
		}

		float Smooth(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		float EaseOut(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return 1.0f - (1.0f - t) * (1.0f - t);
		}

		// The hero's strikes (none of the last few again, and each may play on either side).
		constexpr ClipId StrikeClips[] = { ClipId::JabL, ClipId::CrossR, ClipId::HookL, ClipId::FrontKickR, ClipId::UppercutR, ClipId::RoundhouseL,
			ClipId::ElbowL, ClipId::KneeR, ClipId::TailWhip, ClipId::SpinKick, ClipId::HammerfistR, ClipId::SideKickL, ClipId::AxeKickR,
			ClipId::BodyHookR, ClipId::Headbutt, ClipId::SweepL, ClipId::JumpKneeL, ClipId::SpinElbowR, ClipId::Haymaker, ClipId::DoublePalm,
			ClipId::LowKickR, ClipId::PushKickL, ClipId::ElbowDownR, ClipId::JumpSpinKick };
		// Up close (a step or less): the tight ones.
		constexpr ClipId CloseClips[] = { ClipId::ElbowL, ClipId::KneeR, ClipId::Headbutt, ClipId::BodyHookR, ClipId::SpinElbowR, ClipId::HookL,
			ClipId::UppercutR, ClipId::DoublePalm, ClipId::HammerfistR, ClipId::JumpKneeL, ClipId::ElbowDownR, ClipId::LowKickR };

		bool IsKick(ClipId clip)
		{
			return clip == ClipId::FrontKickR || clip == ClipId::RoundhouseL || clip == ClipId::KneeR || clip == ClipId::FlyingKick ||
				clip == ClipId::DropKick || clip == ClipId::SpinKick || clip == ClipId::TailWhip || clip == ClipId::SideKickL ||
				clip == ClipId::AxeKickR || clip == ClipId::SweepL || clip == ClipId::JumpKneeL || clip == ClipId::LowKickR || clip == ClipId::PushKickL ||
				clip == ClipId::JumpSpinKick;
		}

		float EnemyDamage(Look look)
		{
			return look == Look::BatThug ? 18.0f : (look == Look::Ninja ? 14.0f : 10.0f);
		}

		// Each kind of thug has more than one attack: a thug punches, hooks or kicks; a bat comes
		// down overhead or round flat; a ninja thrusts or spin kicks.
		int AttackVariants(Look look)
		{
			return look == Look::Thug ? 3 : 2;
		}

		ClipId WindupClip(Look look, int variant = 0)
		{
			switch (look)
			{
			case Look::BatThug: return variant == 1 ? ClipId::BatSideWindup : ClipId::BatWindup;
			case Look::Ninja: return variant == 1 ? ClipId::NinjaSpinWindup : ClipId::NinjaWindup;
			default: return variant == 1 ? ClipId::ThugHookWindup : (variant == 2 ? ClipId::ThugKickWindup : ClipId::PunchWindup);
			}
		}

		ClipId AttackClip(Look look, int variant = 0)
		{
			switch (look)
			{
			case Look::BatThug: return variant == 1 ? ClipId::BatSide : ClipId::BatSwing;
			case Look::Ninja: return variant == 1 ? ClipId::NinjaSpin : ClipId::NinjaStrike;
			default: return variant == 1 ? ClipId::ThugHook : (variant == 2 ? ClipId::ThugKick : ClipId::Punch);
			}
		}

		// What the attack swings with (the counter catches that: a wrist, or a kicking ankle).
		Joint AttackJoint(Look look, int variant)
		{
			if (look == Look::Thug && variant == 1)
			{
				return HandL;
			}

			if ((look == Look::Thug && variant == 2) || (look == Look::Ninja && variant == 1))
			{
				return FootR;
			}

			return HandR;
		}

		int SpecialCost(int which)
		{
			constexpr int Costs[] = { 0, 5, 8, 6, 12 };
			return which >= 1 && which <= 4 ? Costs[which] : 99;
		}

		void SetMaterial(Engine::Scene& scene, entt::entity entity, std::uint32_t material)
		{
			if (entity == entt::null || !scene.GetRegistry().valid(entity))
			{
				return;
			}

			if (auto* skin = scene.GetRegistry().try_get<Engine::SkinnedMeshRenderer>(entity))
			{
				skin->MaterialSet = material;
			}
		}

	} // namespace

	// --- Targets ----------------------------------------------------------------------------------

	int ManCatGame::NearestEnemy(const glm::vec3& from, float range, bool standingOnly, int skip) const
	{
		int best = -1;
		float bestDistance = range;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& enemy = enemies[i];

			if (int(i) == skip || !enemy.Alive() || (standingOnly && !enemy.Standing()))
			{
				continue;
			}

			const float d = glm::length(enemy.Position - from);

			if (d < bestDistance)
			{
				bestDistance = d;
				best = int(i);
			}
		}

		return best;
	}

	int ManCatGame::PickTarget(const glm::vec3& direction, float reach, bool allowDown) const
	{
		const bool steered = glm::length(direction) > 0.2f;
		const glm::vec3 facing = Forward(player.Yaw);
		int best = -1;
		float bestScore = 1e9f;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& enemy = enemies[i];

			if (!enemy.Alive() || (!allowDown && !enemy.Standing()) || std::abs(enemy.Position.y - player.Position.y) > 2.5f)
			{
				continue;
			}

			const glm::vec3 to = Flat(enemy.Position - player.Position);
			const float d = glm::length(to);

			if (d > reach)
			{
				continue;
			}

			const glm::vec3 dir = d > 1e-3f ? to / d : facing;
			float score = d * (steered ? 0.07f : 0.3f);

			if (steered)
			{
				// The aim picks (the camera or the stick): the thug you look at wins over a nearer
				// one off to the side, however far across the crowd he is.
				const float align = glm::dot(dir, glm::normalize(direction));

				if (align < (d > 6.0f ? 0.6f : 0.3f) && d > 2.0f)
				{
					continue;
				}

				score += (1.0f - align) * 16.0f;
			}
			else
			{
				score += (1.0f - glm::dot(dir, facing)) * 1.2f;
			}

			// Keep hitting the one already being hit, a little, unless aimed elsewhere.
			if (int(i) == player.Target && !steered)
			{
				score -= 0.4f;
			}

			if (score < bestScore)
			{
				bestScore = score;
				best = int(i);
			}
		}

		return best;
	}

	// --- The hero's moves ---------------------------------------------------------------------------

	void ManCatGame::BeginStrike(int target, bool crit, float minImpact)
	{
		Player& p = player;
		const float tempo = 1.0f + (p.Freeflow ? 0.22f : 0.0f) + std::min(p.Combo, 25) * 0.012f;
		ClipId clip = ClipId::JabL;
		glm::vec3 to(0.0f);
		float distance = 0.0f;

		if (target >= 0)
		{
			to = Flat(enemies[std::size_t(target)].Position - p.Position);
			distance = glm::length(to);
		}

		const glm::vec3 dir = distance > 1e-3f ? to / distance : Forward(p.Yaw);

		if (crit)
		{
			clip = ClipId::Crit;
		}
		else if (target >= 0 && distance > 4.6f)
		{
			clip = (p.Combo % 2 == 0) ? ClipId::FlyingKick : ClipId::DropKick;
		}
		else if (target >= 0 && distance < 2.6f && glm::dot(Forward(p.Yaw), dir) < -0.35f)
		{
			clip = ClipId::BackfistR;
		}
		else
		{
			// Up close the tight blows; otherwise anything. Never one of the last four.
			const bool close = target >= 0 && distance < 1.7f;
			const ClipId* pool = close ? CloseClips : StrikeClips;
			const int count = close ? int(std::size(CloseClips)) : int(std::size(StrikeClips));
			const auto recent = [&](ClipId id) { return std::find(p.RecentClips.begin(), p.RecentClips.end(), id) != p.RecentClips.end(); };
			int pick = std::uniform_int_distribution<int>(0, count - 1)(random);

			for (int tries = 0; tries < count && recent(pool[pick]); ++tries)
			{
				pick = (pick + 1) % count;
			}

			clip = pool[pick];
		}

		std::rotate(p.RecentClips.rbegin(), p.RecentClips.rbegin() + 1, p.RecentClips.rend());
		p.RecentClips[0] = clip;

		// Every blow its own: either side of the body, a little lower or taller, more or less
		// turned, the head tucked or up, the tempo nudged.
		{
			std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
			p.StrikeMirror = clip != ClipId::Crit && std::uniform_int_distribution<int>(0, 1)(random) == 1;
			p.StrikeStyle = MakePose({ { Spine, 5.0f * unit(random), 8.0f * unit(random), 4.0f * unit(random) }, { Chest, 0.0f, 7.0f * unit(random), 0.0f },
										 { Head, 6.0f * unit(random), 6.0f * unit(random), 4.0f * unit(random) } },
				glm::vec3(0.0f, -0.05f * std::max(0.0f, unit(random)), 0.0f));
			// MakePose starts from a relaxed stance; keep only the twists listed (an additive layer).
			for (std::size_t j = 0; j < JointCount; ++j)
			{
				if (j != Spine && j != Chest && j != Head)
				{
					p.StrikeStyle.Rotation[j] = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
				}
			}
		}

		const float tempoJitter = 1.0f + 0.08f * std::uniform_real_distribution<float>(-1.0f, 1.0f)(random);
		const Clip& c = GetClip(clip);
		const float travel = target >= 0 ? std::max(0.0f, distance - 1.0f) : 0.0f;
		// Long gaps are crossed in one quick, readable flight (a launch, about 30 m/s through the
		// air, and the blow gathering on arrival), the blow landing as he gets there.
		const bool leap = travel > 3.0f;
		p.MoveImpact = std::max({ c.Impact / tempo, leap ? 0.1f + travel / 30.0f : travel / 40.0f, minImpact });
		p.MoveLength = p.MoveImpact + (c.Duration - c.Impact) / tempo * 0.8f;
		p.Mode = PlayerMode::Fight;
		p.Kind = Player::Move::Strike;
		p.Target = target;
		p.MoveTime = 0.0f;
		p.Landed = false;
		p.MoveIsCrit = crit;
		p.LastClip = clip;
		p.LungeFrom = p.Position;
		p.LungeTo = target >= 0 ? p.Position + dir * travel : p.Position + dir * 0.4f;
		p.Velocity = glm::vec3(0.0f);
		p.Yaw = YawOf(dir);
		p.HardHit = false;
		p.PendingClip = ClipId::Count;

		if (leap)
		{
			// The flight in its own pose; the clip at its own tempo, timed to land on arrival.
			p.PendingClip = clip;
			p.ClipSpeed = tempo;
			p.ClipStart = std::max(0.0f, p.MoveImpact - c.Impact / tempo);
			p.Action = ClipId::Count;
			Dust(p.Position, 0.35f);
		}
		else
		{
			PlayClip(p, clip, c.Impact / std::max(0.05f, p.MoveImpact) * tempoJitter);
			p.ActionMirror = p.StrikeMirror;
			p.ActionStyle = p.StrikeStyle;
		}

		p.FightMoves.push_back(clip);
		sounds.PlayAt("whoosh", p.Position, travel > 3.0f ? 0.9f : 0.5f);

		if (travel > 3.0f)
		{
			// A long lunge across the crowd: the edges streak.
			Kick(0.18f + std::min(travel, 10.0f) * 0.02f, 3.0f, 0.08f, 0.0f);
		}
	}

	void ManCatGame::BeginCounter()
	{
		Player& p = player;

		if (p.Lockout > 0.0f)
		{
			return;
		}

		countered.clear();

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& e = enemies[i];
			const bool threat = e.State == EnemyState::Windup || e.State == EnemyState::Attack || e.State == EnemyState::ChairWindup;

			if (threat && glm::length(e.Position - p.Position) < 8.0f)
			{
				countered.push_back(int(i));
			}
		}

		std::sort(countered.begin(), countered.end(), [&](int a, int b) { return enemies[std::size_t(a)].Timer < enemies[std::size_t(b)].Timer; });

		if (countered.size() > 3)
		{
			countered.resize(3);
		}

		// Thrown chairs: caught out of the air and sent back.
		int returned = 0;

		for (Chair& chair : chairs)
		{
			if (chair.Status == Chair::State::Thrown && glm::length(chair.Position - (p.Position + glm::vec3(0, 1, 0))) < 9.0f)
			{
				chair.Status = Chair::State::Returned;
				chair.Target = chair.Holder >= 0 && chair.Holder < int(enemies.size()) && enemies[std::size_t(chair.Holder)].Alive()
					? chair.Holder
					: NearestEnemy(p.Position, 25.0f, true);
				chair.Timer = 0.0f;
				++returned;
				sounds.PlayAt("chair_throw", chair.Position, 1.0f);
			}
		}

		if (countered.empty() && returned == 0)
		{
			return;
		}

		p.CounterWhiffs = 0;

		if (returned > 0)
		{
			AddCombo(returned, returned);
			p.FightCounters += returned;
			Flash(glm::vec3(0.5f, 0.8f, 1.0f), 0.15f);
		}

		if (countered.empty())
		{
			PlayClip(p, ClipId::Throw, 1.6f);
			return;
		}

		for (int index : countered)
		{
			Enemy& e = enemies[std::size_t(index)];
			const bool held = index == countered.front();

			if (e.Chair >= 0)
			{
				// The chair drops out of a countered thug's hands.
				Chair& chair = chairs[std::size_t(e.Chair)];
				chair.Status = Chair::State::Thrown;
				chair.Velocity = glm::vec3(0.0f, 1.0f, 0.0f);
				chair.Holder = -1;
				e.Chair = -1;
			}

			e.State = EnemyState::Stagger;
			e.Countered = true;
			e.Cooldown = std::max(e.Cooldown, 1.5f);

			if (held)
			{
				// The one he answers is caught by the wrist: frozen in his swing, his fist
				// short of its mark, until the blow comes back at him.
				const ClipId swing = AttackClip(e.Kind, e.Variant);
				PlayClip(e, swing, 1.0f);
				e.ActionTime = GetClip(swing).Impact * 0.8f;
				e.ActionSpeed = 0.0f;
				e.Timer = 2.0f;
				e.Caught = 2.0f; // Released by the blow (or this, if it never comes).
				e.Shove = glm::vec3(0.0f);
			}
			else
			{
				// The rest have their swings knocked aside and reel off them.
				e.Timer = 0.9f;
				PlayClip(e, ClipId::Hit, 0.6f);
				Jolt(e, FlatDirection(e.Position - p.Position, Forward(p.Yaw)), 1.1f);
			}
		}

		const Enemy& first = enemies[std::size_t(countered.front())];
		const glm::vec3 to = Flat(first.Position - p.Position);
		const float distance = glm::length(to);
		const glm::vec3 dir = distance > 1e-3f ? to / distance : Forward(p.Yaw);
		const float travel = std::max(0.0f, distance - 0.95f);
		p.Mode = PlayerMode::Fight;
		p.Kind = Player::Move::Counter;
		p.Target = countered.front();
		p.MoveTime = 0.0f;
		// Step in and close a hand on the wrist, then strike with the other while holding on.
		p.CatchTime = std::max(0.12f, travel / 24.0f);
		p.Caught = false;
		p.MoveImpact = p.CatchTime + 0.2f;
		p.MoveLength = p.MoveImpact + 0.3f;
		p.Landed = false;
		p.MoveIsCrit = false;
		p.LungeFrom = p.Position;
		p.LungeTo = p.Position + dir * travel;
		p.Yaw = YawOf(dir);
		p.Invulnerable = std::max(p.Invulnerable, p.MoveLength + 0.15f);
		// The counter clip's block (its guard hand up, at 0.1 s) meets the wrist at the catch.
		PlayClip(p, ClipId::Counter, 0.1f / p.CatchTime);
		p.HandLeft = true;
		sounds.PlayAt("whoosh", p.Position, 0.8f);

		if (countered.size() > 1)
		{
			// Two or three at once: time slows for the multi counter.
			SetSlowMotion(0.3f, 0.7f);
			sounds.Play("slowmo", 0.7f);
			Kick(0.35f, -6.0f, 0.3f, 0.1f);
		}
	}

	void ManCatGame::BeginStun()
	{
		Player& p = player;
		p.Mode = PlayerMode::Fight;
		p.Kind = Player::Move::Stun;
		p.Target = -1;
		p.MoveTime = 0.0f;
		p.MoveImpact = GetClip(ClipId::CapeStun).Impact;
		p.MoveLength = 0.42f;
		p.Landed = false;
		p.LungeFrom = p.Position;
		p.LungeTo = p.Position;
		// Three stuns inside 1.4 s: the ultra stun, a full spin that floors the whole group.
		p.StunTimes[std::size_t(p.StunCursor)] = realTime;
		p.StunCursor = (p.StunCursor + 1) % int(p.StunTimes.size());
		int quick = 0;

		for (const float at : p.StunTimes)
		{
			quick += at > 0.0f && realTime - at < 1.4f ? 1 : 0;
		}

		p.UltraStun = quick >= 3;

		if (p.UltraStun)
		{
			p.StunTimes.fill(0.0f);
			p.MoveLength = 0.6f;
			PlayClip(p, ClipId::SpinKick, 1.1f);
			sounds.PlayAt("cape_flap", p.Position, 1.0f);
			sounds.PlayAt("whoosh", p.Position, 1.0f);
			return;
		}

		const int near = PickTarget(MoveDirection(controls), 5.0f, false);

		if (near >= 0)
		{
			p.Yaw = YawOf(FlatDirection(enemies[std::size_t(near)].Position - p.Position, Forward(p.Yaw)));
		}

		PlayClip(p, ClipId::CapeStun, 1.0f);
		sounds.PlayAt("cape_flap", p.Position, 1.0f);
	}

	void ManCatGame::BeginEvade(const glm::vec3& direction)
	{
		Player& p = player;
		const glm::vec3 dir = glm::length(direction) > 0.2f ? glm::normalize(Flat(direction)) : -Forward(p.Yaw);
		// Vault over whoever is in the way, else roll clear.
		int over = -1;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const glm::vec3 to = Flat(enemies[i].Position - p.Position);

			if (enemies[i].Standing() && glm::length(to) < 2.6f && glm::dot(glm::normalize(to + 1e-4f), dir) > 0.5f)
			{
				over = int(i);
				break;
			}
		}

		p.Mode = PlayerMode::Fight;
		p.Kind = Player::Move::Evade;
		p.Target = over;
		p.MoveTime = 0.0f;
		p.MoveImpact = 10.0f; // Nothing lands.
		p.MoveLength = 0.5f;
		p.Landed = true;
		p.LungeFrom = p.Position;
		p.LungeTo = over >= 0 ? enemies[std::size_t(over)].Position + dir * 1.5f : p.Position + dir * 3.2f;
		p.LungeTo.y = p.Position.y;
		p.Yaw = YawOf(dir);
		p.Invulnerable = std::max(p.Invulnerable, 0.5f);
		p.ComboTimer = std::max(p.ComboTimer, 1.5f);
		PlayClip(p, ClipId::Flip, 1.2f);
		sounds.PlayAt("whoosh", p.Position, 0.9f);
		sounds.PlayAt("cape_flap", p.Position, 0.6f);
	}

	bool ManCatGame::BeginVault(const glm::vec3& direction)
	{
		Player& p = player;
		const glm::vec3 dir = glm::length(Flat(direction)) > 0.2f ? glm::normalize(Flat(direction)) : Forward(p.Yaw);
		int over = -1;
		float best = 1e9f;
		bool slam = false;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& e = enemies[i];
			const glm::vec3 to = Flat(e.Position - p.Position);
			const float d = glm::length(to);
			const float facing = d > 1e-3f ? glm::dot(to / d, dir) : 1.0f;
			const bool stunned = e.State == EnemyState::Stunned;

			if (!e.Standing() || std::abs(e.Position.y - p.Position.y) > 2.5f || d > (stunned ? 4.2f : 3.6f) || (d > 1.4f && facing < (stunned ? 0.2f : 0.55f)))
			{
				continue;
			}

			// A stunned thug in reach is always the one (the slam); otherwise the one most ahead.
			const float score = d * (1.6f - facing) - (stunned ? 100.0f : 0.0f);

			if (score < best)
			{
				best = score;
				over = int(i);
				slam = stunned;
			}
		}

		if (over < 0)
		{
			return false;
		}

		Enemy& e = enemies[std::size_t(over)];
		const glm::vec3 to = Flat(e.Position - p.Position);
		const glm::vec3 way = glm::length(to) > 0.2f ? glm::normalize(to) : dir;
		p.Mode = PlayerMode::Fight;
		p.Target = over;
		p.MoveTime = 0.0f;
		p.Landed = false;
		p.LungeFrom = p.Position;
		p.Yaw = YawOf(way);
		p.Velocity = glm::vec3(0.0f);
		p.PendingClip = ClipId::Count;
		bufferedStrike = false;
		p.ComboTimer = std::max(p.ComboTimer, 2.0f);

		if (slam)
		{
			// Up off his shoulders, a beat at the top, and down on him with everything.
			p.Kind = Player::Move::Slam;
			p.MoveImpact = 0.62f;
			p.MoveLength = 0.95f;
			p.LungeTo = e.Position;
			p.Invulnerable = std::max(p.Invulnerable, 1.0f);
			e.Timer = std::max(e.Timer, 1.2f);
			PlayClip(p, ClipId::Flip, 1.4f);
			PlayClip(e, ClipId::Hit, 1.4f);
			Jolt(e, way, 1.2f);
			sounds.PlayAt("whoosh", p.Position, 1.0f);
			sounds.PlayAt("cape_flap", p.Position, 0.9f);
			Kick(0.2f, 4.0f, 0.15f, 0.0f);
			return true;
		}

		// The hurdle: a hand on his back, over him, landing beyond him facing on.
		p.Kind = Player::Move::Vault;
		p.MoveImpact = 0.24f; // The hand plants on his back.
		p.MoveLength = 0.56f;
		p.LungeTo = e.Position + way * 1.7f;
		p.LungeTo.y = GroundAt(*city, p.LungeTo.x, p.LungeTo.z, e.Position.y + 0.6f);
		PushOut(*city, p.LungeTo, 0.38f, 1.8f);
		p.Invulnerable = std::max(p.Invulnerable, 0.6f);
		PlayClip(p, ClipId::Flip, 1.25f);
		sounds.PlayAt("whoosh", p.Position, 0.9f);
		sounds.PlayAt("cape_flap", p.Position, 0.6f);
		return true;
	}

	void ManCatGame::BeginSpecial(int which)
	{
		Player& p = player;
		const int cost = SpecialCost(which);

		if (p.Meter < cost || !InFight())
		{
			sounds.Play("ui", 0.4f);
			return;
		}

		const int target = PickTarget(MoveDirection(controls), 9.0f, which == 2);

		if (target < 0 && which != 2 && which != 3)
		{
			sounds.Play("ui", 0.4f);
			return;
		}

		p.Meter -= cost;
		++p.FightSpecials;
		p.Mode = PlayerMode::Fight;
		p.Kind = Player::Move::Special;
		p.Special = which;
		p.Target = target;
		p.MoveTime = 0.0f;
		p.Landed = false;
		p.LungeFrom = p.Position;
		p.LungeTo = p.Position;
		p.Invulnerable = 2.5f;
		p.Chain.clear();
		duck = 1.0f;
		sounds.Play("special", 1.0f);
		Flash(glm::vec3(1.0f, 0.85f, 0.5f), 0.2f);
		Kick(0.3f, -5.0f, 0.4f, 0.15f);

		const auto lungeTo = [&](int index)
		{
			const glm::vec3 to = Flat(enemies[std::size_t(index)].Position - p.Position);
			const float d = glm::length(to);
			const glm::vec3 dir = d > 1e-3f ? to / d : Forward(p.Yaw);
			p.LungeTo = p.Position + dir * std::max(0.0f, d - 1.0f);
			p.Yaw = YawOf(dir);
		};

		switch (which)
		{
		case 1: // Special takedown: one thug, out cold.
			lungeTo(target);
			p.MoveImpact = 0.32f;
			p.MoveLength = 0.85f;
			PlayClip(p, ClipId::SpinKick, GetClip(ClipId::SpinKick).Impact / p.MoveImpact);
			SetSlowMotion(0.3f, 0.9f);
			break;
		case 2: // Caterang Storm: leap and rain caterangs on everyone near.
			p.MoveImpact = 0.38f;
			p.MoveLength = 1.25f;
			PlayClip(p, ClipId::Throw, 0.7f);
			SetSlowMotion(0.25f, 1.6f);
			sounds.Play("slowmo", 1.0f);
			sounds.PlayAt("meow", p.Position, 1.0f);
			break;
		case 3: // Tail Whirl: everyone in reach goes down.
			p.MoveImpact = 0.3f;
			p.MoveLength = 0.75f;
			PlayClip(p, ClipId::TailWhip, GetClip(ClipId::TailWhip).Impact / p.MoveImpact);
			SetSlowMotion(0.4f, 0.6f);
			break;
		case 4: // Nine Lives: three takedowns in a chain.
		{
			std::vector<std::pair<float, int>> near;

			for (std::size_t i = 0; i < enemies.size(); ++i)
			{
				if (enemies[i].Standing() && glm::length(enemies[i].Position - p.Position) < 14.0f)
				{
					near.push_back({ glm::length(enemies[i].Position - p.Position), int(i) });
				}
			}

			std::sort(near.begin(), near.end());

			for (std::size_t i = 0; i < near.size() && i < 3; ++i)
			{
				p.Chain.push_back(near[i].second);
			}

			p.Target = p.Chain.empty() ? -1 : p.Chain.front();

			if (p.Target >= 0)
			{
				lungeTo(p.Target);
			}

			p.MoveImpact = 0.26f;
			p.MoveLength = 0.55f;
			PlayClip(p, ClipId::FlyingKick, GetClip(ClipId::FlyingKick).Impact / p.MoveImpact);
			SetSlowMotion(0.3f, 2.2f);
			sounds.Play("slowmo", 1.0f);
			break;
		}
		default:
			break;
		}
	}

	void ManCatGame::LandPlayerMove()
	{
		Player& p = player;
		p.Landed = true;
		const glm::vec3 facing = Forward(p.Yaw);
		Enemy* target = p.Target >= 0 && p.Target < int(enemies.size()) ? &enemies[std::size_t(p.Target)] : nullptr;
		const float reach = target ? glm::length(Flat(target->Position - p.Position)) : 99.0f;

		switch (p.Kind)
		{
		case Player::Move::Strike:
		{
			p.CritOpen = realTime;

			if (p.HardHit && target && target->Alive() && reach < 3.8f)
			{
				// The end of the claw's pull: one hard hit that puts him on the floor.
				p.HardHit = false;
				KnockDown(p.Target, facing, 12.0f, target->Hits >= 1);
				AddCombo(2, 2);
				++p.FightHits;
				++p.FightCrits;
				critFlash = 1.0f;
				sounds.PlayAt("crit", target->Position, 1.0f);
				sounds.PlayAt("kick", target->Position, 1.0f);
				HitStop(0.1f);
				Kick(0.3f, -4.0f, 0.4f, 0.35f);
				Flash(glm::vec3(1.0f, 0.82f, 0.4f), 0.15f);
				break;
			}

			p.HardHit = false;

			if (!target || reach > 3.0f || !target->Alive())
			{
				// A whiff breaks the combo.
				if (InFight() && p.Combo > 0)
				{
					BreakCombo();
				}

				break;
			}

			if (target->Kind == Look::Ninja && !p.MoveIsCrit && target->Standing() && target->State != EnemyState::Stunned &&
				target->State != EnemyState::Frozen && target->State != EnemyState::Stagger &&
				glm::dot(Forward(target->Yaw), -FlatDirection(target->Position - p.Position, facing)) > 0.2f &&
				std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < 0.6f)
			{
				// The ninja blocks, then ripostes (counter it).
				target->State = EnemyState::Blocking;
				target->Timer = 0.38f;
				PlayClip(*target, ClipId::Block, 1.0f);
				sounds.PlayAt("block", target->Position, 1.0f);
				Spark(JointWorld(*target, HandR), glm::vec3(1.0f, 0.95f, 0.8f), 14, 4.0f);
				HitStop(0.04f);
				Shake(0.1f);
				p.ComboTimer = std::max(p.ComboTimer, 1.2f);
				break;
			}

			const float damage = p.MoveIsCrit ? 2.0f : 1.0f;
			HitEnemy(p.Target, facing, damage, p.MoveIsCrit, false);
			// The blow's weight comes back through his own body.
			Jolt(p, -facing, p.MoveIsCrit ? 0.55f : 0.3f);
			AddCombo(p.MoveIsCrit ? 2 : 1, p.MoveIsCrit ? 2 : 1);
			++p.FightHits;
			sounds.PlayAt(IsKick(p.LastClip) ? "kick" : "punch", target->Position, 1.0f);

			if (p.MoveIsCrit)
			{
				++p.FightCrits;
				critFlash = 1.0f;
				sounds.PlayAt("crit", target->Position, 1.0f);
				HitStop(0.09f);
				Kick(0.22f, -3.0f, 0.35f, 0.22f);
				Flash(glm::vec3(1.0f, 0.8f, 0.35f), 0.12f);
			}
			else
			{
				HitStop(p.Freeflow ? 0.04f : 0.055f);
				Shake(0.1f + std::min(p.Combo, 20) * 0.004f);
			}

			break;
		}
		case Player::Move::Counter:
		{
			for (std::size_t n = 0; n < countered.size(); ++n)
			{
				const int index = countered[n];

				if (index < 0 || index >= int(enemies.size()) || !enemies[std::size_t(index)].Alive())
				{
					continue;
				}

				Enemy& e = enemies[std::size_t(index)];
				e.Countered = false;
				e.Caught = 0.0f;
				const glm::vec3 dir = FlatDirection(e.Position - p.Position, facing);

				if (e.Kind == Look::BatThug && e.Armed)
				{
					// Countering a bat disarms it.
					e.Armed = false;
					sounds.PlayAt("bat_hit", e.Position, 0.8f);
				}

				HitEnemy(index, dir, 1.5f, false, false);
				AddCombo(1, 1);
				++p.FightCounters;
				sounds.PlayAt("counter", e.Position, 1.0f);
				sounds.PlayAt(n % 2 == 0 ? "punch" : "kick", e.Position, 0.9f);
			}

			HitStop(0.07f);
			Kick(0.15f, -2.0f, 0.2f, 0.2f);
			Flash(glm::vec3(0.55f, 0.8f, 1.0f), 0.1f);
			p.CritOpen = realTime;

			// The parry holds: untouchable through the recovery and the window to hit back.
			if (!countered.empty())
			{
				p.RiposteTarget = countered.front();
				p.RiposteUntil = realTime + 0.7f;
				p.Invulnerable = std::max(p.Invulnerable, (p.MoveLength - p.MoveTime) + 0.7f);
			}

			countered.clear();
			break;
		}
		case Player::Move::Vault:
		{
			if (target && target->Standing())
			{
				// Shoved down and forward by the hand on his back.
				target->State = EnemyState::Stagger;
				target->Timer = 0.55f;
				target->Shove += facing * 3.0f;
				PlayClip(*target, ClipId::Hit, 1.2f);
				Jolt(*target, facing + glm::vec3(0.0f, -1.0f, 0.0f), 1.3f);
				sounds.PlayAt("grunt", target->Position, 0.7f);
			}

			break;
		}
		case Player::Move::Slam:
		{
			// Down on him: out cold, and everyone close is thrown off their feet.
			if (target && target->Alive())
			{
				target->Health -= 4.0f;
				KnockDown(p.Target, facing * 0.3f + glm::vec3(0.0f, -1.0f, 0.0f), 15.0f, true);
			}

			int thrown = 0;

			for (std::size_t i = 0; i < enemies.size(); ++i)
			{
				Enemy& e = enemies[i];
				const glm::vec3 apart = Flat(e.Position - p.Position);
				const float d = glm::length(apart);

				if (int(i) != p.Target && e.Standing() && d < 3.4f)
				{
					KnockDown(int(i), (d > 1e-3f ? apart / d : facing) + glm::vec3(0.0f, 0.4f, 0.0f), 9.0f, false);
					++thrown;
				}
			}

			AddCombo(3 + thrown, 3);
			++p.FightHits;
			++p.FightCrits;
			critFlash = 1.0f;
			Dust(p.Position, 1.5f);
			Spark(p.Position + glm::vec3(0.0f, 0.2f, 0.0f), glm::vec3(1.0f, 0.85f, 0.6f), 50, 7.0f);
			sounds.PlayAt("crit", p.Position, 1.0f);
			sounds.PlayAt("kick", p.Position, 1.0f);
			sounds.PlayAt("land", p.Position, 1.0f);
			HitStop(0.12f);
			Shake(0.55f);
			Kick(0.5f, -7.0f, 0.55f, 0.45f);
			Flash(glm::vec3(1.0f, 0.85f, 0.5f), 0.2f);
			SetSlowMotion(0.3f, 0.4f);
			break;
		}
		case Player::Move::Stun:
		{
			int stunned = 0;

			for (std::size_t i = 0; i < enemies.size(); ++i)
			{
				Enemy& e = enemies[i];
				const glm::vec3 to = Flat(e.Position - p.Position);
				const float d = glm::length(to);

				const bool caught = p.UltraStun ? d < 7.5f : (d < 4.2f && (d < 1.2f || glm::dot(to / d, facing) > 0.15f));

				if (e.Standing() && caught)
				{
					e.State = EnemyState::Stunned;
					e.Timer = (e.Kind == Look::Ninja ? 2.8f : 2.6f) * (p.UltraStun ? 1.6f : 1.0f);
					PlayClip(e, ClipId::Hit, 0.8f);
					Jolt(e, d > 1e-3f ? to / d : facing, p.UltraStun ? 1.4f : 0.8f);

					if (e.Chair >= 0 && chairs[std::size_t(e.Chair)].Status == Chair::State::Carried)
					{
						chairs[std::size_t(e.Chair)].Status = Chair::State::Thrown;
						chairs[std::size_t(e.Chair)].Velocity = glm::vec3(0.0f, 1.0f, 0.0f);
						chairs[std::size_t(e.Chair)].Holder = -1;
						e.Chair = -1;
					}

					++stunned;
				}
			}

			if (p.UltraStun)
			{
				// The ultra stun: a ring of dust and a slam of the cape round the whole group.
				Dust(p.Position, 1.2f);
				Spark(p.Position + glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.6f, 0.75f, 1.0f), 60, 8.0f);
				Kick(0.35f, -4.0f, 0.4f, 0.3f);
				Flash(glm::vec3(0.55f, 0.75f, 1.0f), 0.15f);
				HitStop(0.08f);
				SetSlowMotion(0.4f, 0.4f);
			}

			if (stunned > 0)
			{
				sounds.PlayAt("stun", p.Position, 1.0f);
				p.ComboTimer = std::max(p.ComboTimer, 2.0f);
				AddCombo(0, 1);
				Shake(0.12f);
				Kick(0.12f, -2.0f, 0.15f, 0.0f);
			}

			// A sweep of dust off the cape.
			Spark(p.Position + glm::vec3(0.0f, 1.0f, 0.0f) + facing * 0.6f, glm::vec3(0.6f, 0.65f, 0.75f), 26, 5.0f);

			break;
		}
		case Player::Move::Takedown:
		{
			if (target && target->Alive())
			{
				KnockDown(p.Target, -glm::vec3(0, 1, 0) * 0.3f + facing * 0.2f, 4.0f, true);
				sounds.PlayAt("punch", target->Position, 1.0f);
				AddCombo(1, 1);
				HitStop(0.1f);
				Kick(0.25f, -4.0f, 0.3f, 0.4f);
			}

			break;
		}
		case Player::Move::Special:
		{
			switch (p.Special)
			{
			case 1:
				if (target && target->Alive())
				{
					KnockDown(p.Target, facing, 12.0f, true);
					AddCombo(1, 0);
					HitStop(0.12f);
					Kick(0.45f, -6.0f, 0.5f, 0.5f);
					Flash(glm::vec3(1.0f, 0.9f, 0.6f), 0.25f);
				}

				break;
			case 2:
			{
				// One caterang for everyone in reach: the downed are knocked out, the standing knocked down.
				const glm::vec3 hand = JointWorld(p, HandR);

				for (std::size_t i = 0; i < enemies.size(); ++i)
				{
					if (enemies[i].Alive() && glm::length(enemies[i].Position - p.Position) < 16.0f)
					{
						Projectile storm;
						storm.Kind = Gadget::Caterang;
						storm.Storm = true;
						storm.Target = int(i);
						storm.Position = hand + glm::vec3(0.0f, 0.3f, 0.0f);
						storm.Velocity = glm::normalize(JointWorld(enemies[i], Chest) - storm.Position) * 30.0f + glm::vec3(0.0f, 4.0f, 0.0f);
						storm.Life = 2.0f;
						projectiles.push_back(storm);
						FireGadget(Gadget::Caterang, -2, glm::vec3(0.0f)); // Draws the newest projectile.
					}
				}

				sounds.PlayAt("caterang", p.Position, 1.0f);
				Kick(0.35f, 4.0f, 0.3f, 0.25f);
				break;
			}
			case 3:
			{
				int hit = 0;

				for (std::size_t i = 0; i < enemies.size(); ++i)
				{
					const glm::vec3 to = Flat(enemies[i].Position - p.Position);

					if (enemies[i].Standing() && glm::length(to) < 3.8f)
					{
						KnockDown(int(i), FlatDirection(to, facing), 10.0f, false);
						++hit;
					}
				}

				if (hit > 0)
				{
					AddCombo(hit, 0);
					sounds.PlayAt("kick", p.Position, 1.0f);
					sounds.PlayAt("takedown", p.Position, 0.8f);
					HitStop(0.1f);
					Kick(0.4f, -5.0f, 0.4f, 0.45f);
				}

				break;
			}
			case 4:
			{
				if (target && target->Alive())
				{
					KnockDown(p.Target, facing, 11.0f, true);
					sounds.PlayAt("crit", target->Position, 0.8f);
					AddCombo(1, 0);
					HitStop(0.08f);
					Kick(0.4f, -5.0f, 0.4f, 0.4f);
					Flash(glm::vec3(1.0f, 0.85f, 0.5f), 0.2f);
				}

				break;
			}
			default:
				break;
			}

			break;
		}
		default:
			break;
		}
	}

	void ManCatGame::HitEnemy(int index, const glm::vec3& direction, float damage, bool crit, bool knockOut)
	{
		Enemy& e = enemies[std::size_t(index)];
		const glm::vec3 chest = JointWorld(e, Chest);
		AnnounceArena(e.Arena); // Hit from the dark: the whole crowd knows now.

		if (e.State == EnemyState::Frozen)
		{
			// Ice shatters: out cold.
			sounds.PlayAt("ice_shatter", chest, 1.0f);
			Spark(chest, glm::vec3(0.7f, 0.9f, 1.0f), 50, 7.0f);
			SetMaterial(*this, e.Body, materials.Thug);
			e.Frozen = false;
			KnockDown(index, direction, 8.0f, true);
			HitStop(0.08f);
			Kick(0.2f, -2.0f, 0.3f, 0.3f);
			return;
		}

		e.Health -= damage;
		e.Flinch = 1.0f;
		Jolt(e, direction, crit ? 1.7f : 1.0f);
		Spark(chest + direction * -0.2f, crit ? glm::vec3(1.0f, 0.75f, 0.3f) : glm::vec3(1.0f, 0.92f, 0.8f), crit ? 30 : 14, crit ? 6.0f : 4.0f);

		if (e.State == EnemyState::Down || e.State == EnemyState::GettingUp)
		{
			KnockDown(index, direction, 6.0f, knockOut || e.Health <= 0.0f);
			return;
		}

		if (knockOut || e.Health <= 0.0f)
		{
			const int downs = e.Kind == Look::Ninja ? 2 : 1;
			KnockDown(index, direction, crit ? 11.0f : 8.0f, knockOut || e.Hits >= downs || e.Health <= -1.5f);
			return;
		}

		if (e.Chair >= 0 && chairs[std::size_t(e.Chair)].Status == Chair::State::Carried)
		{
			Chair& chair = chairs[std::size_t(e.Chair)];
			chair.Status = Chair::State::Thrown;
			chair.Velocity = direction * 2.0f + glm::vec3(0.0f, 2.0f, 0.0f);
			chair.Holder = -1;
			e.Chair = -1;
		}

		e.State = EnemyState::Stagger;
		e.Timer = 0.45f;
		e.Shove += Flat(direction) * (crit ? 7.5f : 4.5f); // About 0.4 m back (0.7 m for a crit).
		{
			// How he takes it depends on what hit him: kicks and low blows double him over, high
			// ones rock his head back or spin him; never the same reaction twice running.
			const ClipId blow = player.LastClip;
			const bool low = blow == ClipId::BodyHookR || blow == ClipId::KneeR || blow == ClipId::FrontKickR || blow == ClipId::PushKickL ||
				blow == ClipId::DoublePalm || blow == ClipId::JumpKneeL;
			const bool high = blow == ClipId::UppercutR || blow == ClipId::Headbutt || blow == ClipId::JabL || blow == ClipId::CrossR ||
				blow == ClipId::HammerfistR || blow == ClipId::ElbowDownR;
			const ClipId options[] = { ClipId::Hit, ClipId::HitHead, ClipId::HitGut, ClipId::HitSpin };
			ClipId react = low ? ClipId::HitGut : (high ? ClipId::HitHead : options[std::uniform_int_distribution<int>(0, 3)(random)]);

			if (react == e.Action && std::uniform_int_distribution<int>(0, 1)(random) == 0)
			{
				react = options[std::uniform_int_distribution<int>(0, 3)(random)];
			}

			PlayClip(e, react, 1.1f);
			e.ActionMirror = std::uniform_int_distribution<int>(0, 1)(random) == 1;
		}

		if (std::uniform_int_distribution<int>(0, 3)(random) == 0)
		{
			sounds.PlayAt("grunt", chest, 0.8f);
		}
	}

	void ManCatGame::KnockDown(int index, const glm::vec3& direction, float force, bool out)
	{
		Enemy& e = enemies[std::size_t(index)];

		if (e.State == EnemyState::Out)
		{
			if (e.Body2)
			{
				if (auto* world = GetPhysicsWorld())
				{
					e.Body2->AddImpulse(*world, (direction + glm::vec3(0.0f, 0.3f, 0.0f)) * force * 40.0f, Engine::RagdollPart::Torso);
				}
			}

			return;
		}

		const bool wasDown = e.State == EnemyState::Down;

		if (force >= 9.0f)
		{
			Dust(e.Position, out ? 0.7f : 0.4f); // He hits the ground hard.
		}
		e.State = out ? EnemyState::Out : EnemyState::Down;
		e.Timer = out ? 4.0f : 2.6f; // Thugs scramble back up quickly; the floor is no place to rest.
		e.Flinch = 0.0f;
		e.Zapped = false;
		e.Countered = false;

		if (!out)
		{
			++e.Hits;
		}

		if (e.Frozen)
		{
			SetMaterial(*this, e.Body, materials.Thug);
			e.Frozen = false;
		}

		if (e.Chair >= 0)
		{
			Chair& chair = chairs[std::size_t(e.Chair)];

			if (chair.Status == Chair::State::Carried)
			{
				chair.Status = Chair::State::Thrown;
				chair.Velocity = direction * 3.0f + glm::vec3(0.0f, 2.0f, 0.0f);
				chair.Holder = -1;
			}

			e.Chair = -1;
		}

		const glm::vec3 impulse = (glm::normalize(direction + glm::vec3(0.0f, 0.0001f, 0.0f)) * force + glm::vec3(0.0f, force * 0.35f, 0.0f)) * 45.0f;

		if (wasDown && e.Body2)
		{
			if (auto* world = GetPhysicsWorld())
			{
				e.Body2->AddImpulse(*world, impulse * 0.6f, Engine::RagdollPart::Torso);
			}
		}
		else
		{
			e.Velocity = direction * force * 0.4f;
			StartRagdoll(e, impulse, (std::uniform_real_distribution<float>(-1.0f, 1.0f)(random)) * 4.0f);
		}

		pending.push_back({ "bodyfall", 0.35f, 0.9f, e.Position, true });

		if (!out)
		{
			return;
		}

		// Knocked out: a slam and a boom under the body fall. The last one standing in a fight gets
		// the finishing-blow treatment.
		// Out cold: a heavy crunch with a bright ring on top, a beat of hit stop, and the stars
		// over his head burst away (they appear just to burst if he was never dazed).
		// Every knockout ends on the big finishing hit, not only the last thug of a fight.
		sounds.PlayAt("knockout", e.Position, 1.0f);
		sounds.PlayAt("crit", e.Position, 0.5f);
		pending.push_back({ "takedown", 0.03f, 1.0f, e.Position, false }); // Heard at full, however far.
		HitStop(0.07f);
		Kick(0.12f, -2.0f, 0.2f, 0.05f);
		Spark(e.Position + glm::vec3(0.0f, 0.2f, 0.0f), glm::vec3(0.7f, 0.75f, 0.85f), 18, 3.5f);
		Spark(JointWorld(e, Head), glm::vec3(1.0f, 0.85f, 0.35f), 12, 3.0f);
		e.Halo = 1.0f;
		e.HaloBurst = 0.0f;
		player.FightXp += 50;
		bool anyLeft = false;

		for (const Enemy& other : enemies)
		{
			if (other.Arena == e.Arena && other.Alive())
			{
				anyLeft = true;
				break;
			}
		}

		if (!anyLeft)
		{
			SetSlowMotion(0.18f, 1.5f);
			sounds.Play("slowmo", 1.0f);
			Kick(0.6f, -9.0f, 0.6f, 0.5f);
			Flash(glm::vec3(1.0f, 0.95f, 0.85f), 0.3f);
			duck = 1.0f;
		}
	}

	void ManCatGame::HurtPlayer(float damage, const glm::vec3& from)
	{
		Player& p = player;

		if (p.Invulnerable > 0.0f || p.Mode == PlayerMode::Dead)
		{
			return;
		}

		p.Health -= damage;
		p.FightDamage += int(damage);
		const glm::vec3 away = FlatDirection(p.Position - from, -Forward(p.Yaw));
		// Rocked from the side the blow came from; a beat of hit stop and slow motion so it
		// registers, the camera knocked and the screen bleeding red at the edges.
		Jolt(p, away, 2.3f);
		BreakCombo();
		sounds.PlayAt("punch", p.Position, 1.0f);
		sounds.PlayAt("hiss", p.Position, 0.6f);
		sounds.PlayAt("grunt", p.Position, 0.5f);
		Shake(0.45f);
		Flash(glm::vec3(0.7f, 0.05f, 0.03f), 0.35f);
		Kick(0.1f, -4.0f, 0.7f, 0.15f);
		HitStop(0.08f);
		SetSlowMotion(0.6f, 0.25f);
		Spark(JointWorld(p, Chest) - away * 0.15f, glm::vec3(1.0f, 0.85f, 0.7f), 12, 3.0f);

		if (p.Health <= 0.0f)
		{
			KillPlayer(away * 260.0f + glm::vec3(0.0f, 120.0f, 0.0f));
			return;
		}

		p.Mode = PlayerMode::Fight;
		p.Kind = Player::Move::Hurt;
		p.Target = -1;
		p.MoveTime = 0.0f;
		p.MoveImpact = 10.0f;
		p.MoveLength = 0.55f;
		p.Landed = true;
		p.LungeFrom = p.Position;
		p.LungeTo = p.Position + away * 1.3f;
		p.Invulnerable = 0.9f;
		bufferedStrike = false;
		PlayClip(p, ClipId::Hit, 1.0f);
	}

	void ManCatGame::AddCombo(int hits, int meter)
	{
		Player& p = player;
		const bool wasFreeflow = p.Freeflow;
		p.Combo += hits;
		p.Meter = std::min(p.Meter + meter, 20);
		p.ComboTimer = 2.2f;
		p.BestCombo = std::max(p.BestCombo, p.Combo);
		p.Freeflow = p.Combo >= 3;
		comboPulse = 1.0f;
		p.FightXp += 10 * hits + p.Combo * 2;

		if (p.Freeflow && !wasFreeflow)
		{
			sounds.Play("ui", 0.5f);
		}

		if (p.Combo > 0 && p.Combo % 10 == 0)
		{
			// Every ten: the counter flares.
			critFlash = std::max(critFlash, 0.6f);
		}
	}

	void ManCatGame::BreakCombo()
	{
		player.Combo = 0;
		player.Freeflow = false;
		player.ComboTimer = 0.0f;
		player.Meter = 0;
		player.CritOpen = -1.0f;
	}

	// --- The combat update -----------------------------------------------------------------------------

	void ManCatGame::UpdateCombat(float dt, float realDt, const Controls& input)
	{
		Player& p = player;

		if (p.Combo > 0)
		{
			p.ComboTimer -= realDt;

			if (p.ComboTimer <= 0.0f)
			{
				BreakCombo();
			}
		}

		if (p.Mode == PlayerMode::Dead)
		{
			return;
		}

		const bool fighting = InFight();
		const glm::vec3 wish = MoveDirection(input);

		// Gadgets: aim with a press (or LT), fire with the left button (or RT), double tap to quickfire.
		if (input.Cycle != 0 && input.Gadget == 0)
		{
			p.Selected = Gadget((int(p.Selected) - 1 + input.Cycle + 5) % 5 + 1);
			sounds.Play("ui", 0.3f);
		}

		if (input.Gadget != 0)
		{
			p.Selected = Gadget(std::abs(input.Gadget));

			if (input.Gadget > 0)
			{
				p.Aiming = true;
			}
		}

		if (input.Gamepad)
		{
			p.Aiming = input.AimHeld && p.Mode != PlayerMode::Glide && p.Mode != PlayerMode::Grapple;
		}

		if (input.CancelAim && p.Aiming && !input.Gamepad)
		{
			p.Aiming = false;
		}

		const bool canAct = p.Mode == PlayerMode::Ground || p.Mode == PlayerMode::Fight || p.Mode == PlayerMode::Slide;

		const bool detonate = input.QuickGadget == int(Gadget::Gel) && gelLooked >= 0 && gelLooked < int(gels.size());

		if (detonate)
		{
			// Double tap with a charge in sight: it goes off.
			p.Selected = Gadget::Gel;
			p.Aiming = false;
			Detonate(gels[std::size_t(gelLooked)]);
		}
		else if (input.QuickGadget > 0)
		{
			const Gadget gadget = Gadget(input.QuickGadget);
			p.Selected = gadget;
			p.Aiming = false;
			int target = -1;
			float best = 22.0f;
			const glm::vec3 aim = glm::length(wish) > 0.2f ? glm::normalize(wish) : Forward(cameraYaw);

			for (std::size_t i = 0; i < enemies.size(); ++i)
			{
				const glm::vec3 to = Flat(enemies[i].Position - p.Position);
				const float d = glm::length(to);

				if (enemies[i].Standing() && d < 22.0f)
				{
					const float score = d * (1.6f - glm::dot(to / std::max(d, 0.01f), aim));

					if (score < best)
					{
						best = score;
						target = int(i);
					}
				}
			}

			FireGadget(gadget, target, target >= 0 ? JointWorld(enemies[std::size_t(target)], Chest) : p.Position + Forward(cameraYaw) * 20.0f);
		}
		else if (p.Aiming && input.Fire)
		{
			// What the crosshair is on: the thug nearest the camera ray, else the world.
			glm::vec3 point;
			const int target = AimAt(point);
			FireGadget(p.Selected, target, point);

			if (!input.Gamepad)
			{
				p.Aiming = false;
			}
		}

		const bool strikeInput = (input.Strike || input.Crit) && !p.Aiming;
		// Freeflow aims with the stick, or with the camera when the stick is idle: look at a thug,
		// strike, and the hero flies to him.
		// With the mouse the camera always aims (the keys only move); a pad's stick aims first.
		const glm::vec3 strikeAim = input.Gamepad && glm::length(wish) > 0.2f ? wish : Forward(cameraYaw);

		// Strike in mid-air (a jump, a fall, a wall run) with a thug below and ahead: fly at him
		// feet first and take him down.
		if (input.Strike && !p.Aiming && (p.Mode == PlayerMode::Air || p.Mode == PlayerMode::WallRun) && p.BounceTarget < 0 && BeginBounce(strikeAim, false))
		{
			bufferedStrike = false;
			return;
		}

		// The mash: strikes faster than eight a second.
		if (input.Strike && !p.Aiming)
		{
			p.StrikeTimes[std::size_t(p.StrikeCursor)] = realTime;
			p.StrikeCursor = (p.StrikeCursor + 1) % int(p.StrikeTimes.size());
		}

		int recent = 0;

		for (const float at : p.StrikeTimes)
		{
			recent += at > 0.0f && realTime - at < 0.55f ? 1 : 0;
		}

		const bool mashing = recent >= 5;

		// A beatdown in progress: every press is a blow, a pause (or the tenth blow) the finish.
		if (p.Mode == PlayerMode::Fight && p.Kind == Player::Move::Beatdown)
		{
			Enemy* held = p.Target >= 0 && p.Target < int(enemies.size()) ? &enemies[std::size_t(p.Target)] : nullptr;
			// Looking away at another thug and striking leaves the beatdown for him at once.
			const int elsewhere = input.Strike ? PickTarget(strikeAim, 19.0f, false) : -1;
			const bool away = elsewhere >= 0 && elsewhere != p.Target;
			const bool broken = !held || held->State != EnemyState::Beaten || input.Counter || input.Special != 0 || input.DoubleJump || input.Stun || away;

			if (away)
			{
				bufferedStrike = true;
				bufferedCrit = false;
				bufferedDirection = strikeAim;
			}

			if (broken)
			{
				if (held && held->State == EnemyState::Beaten)
				{
					held->State = EnemyState::Stunned;
					held->Timer = 0.6f;
				}

				p.Mode = PlayerMode::Ground;
				p.Kind = Player::Move::Strike;
			}
			else
			{
				p.BeatIdle += realDt;
				const glm::vec3 to = Flat(held->Position - p.Position);
				const float d = glm::length(to);
				const glm::vec3 dir = d > 1e-3f ? to / d : Forward(p.Yaw);
				p.Yaw = TurnToward(p.Yaw, YawOf(dir), dt * 14.0f);

				if (d > 1.05f)
				{
					p.Position += dir * std::min(d - 1.0f, 6.0f * dt);
					p.Position.y = GroundAt(*city, p.Position.x, p.Position.z, p.Position.y + 0.6f);
				}

				held->Timer = 0.8f;

				if (input.Strike)
				{
					p.BeatIdle = 0.0f;
					++p.BeatHits;
					constexpr ClipId Blows[] = { ClipId::JabL, ClipId::CrossR, ClipId::HookL, ClipId::CrossR, ClipId::ElbowL, ClipId::JabL };
					PlayClip(p, Blows[std::size_t(p.BeatHits) % std::size(Blows)], 2.4f);
					PlayClip(*held, ClipId::Hit, 1.6f);
					held->Flinch = 1.0f;
					Jolt(*held, dir + Right(p.Yaw) * (p.BeatHits % 2 == 0 ? 0.6f : -0.6f), 0.7f);
					held->Shove += dir * 0.8f;
					const glm::vec3 chest = JointWorld(*held, Chest);
					Spark(chest - dir * 0.2f, glm::vec3(1.0f, 0.9f, 0.75f), 10, 3.5f);
					sounds.PlayAt(p.BeatHits % 2 == 0 ? "punch" : "kick", chest, 0.85f);
					AddCombo(1, 1);
					++p.FightHits;
					HitStop(0.02f);
					Shake(0.06f);
				}

				if (p.BeatHits >= 10 || (p.BeatIdle > 0.4f && p.BeatHits > 0) || p.BeatIdle > 0.8f)
				{
					// The finish: an uppercut that lifts him off the floor.
					const bool out = p.BeatHits >= 6 || held->Hits >= 1;
					PlayClip(p, ClipId::UppercutR, 1.3f);
					KnockDown(p.Target, dir + glm::vec3(0.0f, 0.6f, 0.0f), 13.0f, out);
					sounds.PlayAt("crit", held->Position, 1.0f);

					if (!out)
					{
						sounds.PlayAt("takedown", held->Position, 0.9f); // (A knockout plays its own.)
					}
					AddCombo(1, 1);
					SetSlowMotion(0.35f, 0.45f);
					HitStop(0.08f);
					Kick(0.4f, -5.0f, 0.4f, 0.4f);
					Flash(glm::vec3(1.0f, 0.85f, 0.5f), 0.18f);
					p.Kind = Player::Move::Strike;
					p.Landed = true;
					p.Target = -1;
					p.MoveTime = 0.0f;
					p.MoveImpact = 0.0f;
					p.MoveLength = 0.4f;
					p.LungeFrom = p.LungeTo = p.Position;
				}

				return;
			}
		}
		// The counter overrides everything: mid strike, mid evade, staggered by a hit, aiming a
		// gadget. A press waits a moment for a swing to answer (a little early still parries);
		// presses that answer nothing three times running lock it out briefly, so mashing fails.
		p.CounterWhiffClock = std::max(0.0f, p.CounterWhiffClock - realDt);

		if (p.CounterWhiffClock <= 0.0f)
		{
			p.CounterWhiffs = 0;
		}

		if (input.Counter && p.Lockout <= 0.0f)
		{
			p.CounterBuffer = 0.22f;
		}

		const bool grounded = p.Mode == PlayerMode::Ground || p.Mode == PlayerMode::Fight || p.Mode == PlayerMode::Slide;

		if (p.CounterBuffer > 0.0f && grounded && !(p.Kind == Player::Move::Counter && p.Mode == PlayerMode::Fight && !p.Landed))
		{
			bool threat = false;

			for (const Enemy& e : enemies)
			{
				if ((e.State == EnemyState::Windup || e.State == EnemyState::Attack || e.State == EnemyState::ChairWindup) &&
					glm::length(e.Position - p.Position) < 8.0f)
				{
					threat = true;
					break;
				}
			}

			for (const Chair& chair : chairs)
			{
				threat = threat || (chair.Status == Chair::State::Thrown && glm::length(chair.Position - (p.Position + glm::vec3(0, 1, 0))) < 9.0f);
			}

			if (threat)
			{
				p.CounterBuffer = 0.0f;
				p.Aiming = false;
				bufferedStrike = false;
				p.PendingClip = ClipId::Count;
				BeginCounter();
				return;
			}

			p.CounterBuffer -= realDt;

			if (p.CounterBuffer <= 0.0f && ++p.CounterWhiffs >= 3)
			{
				p.Lockout = 0.5f;
				p.CounterWhiffs = 0;
			}

			p.CounterWhiffClock = 1.2f;
		}
		else
		{
			p.CounterBuffer = std::max(0.0f, p.CounterBuffer - realDt);
		}

		// The riposte: a strike in the window after a parry goes straight back at the one parried,
		// a guaranteed critical that puts him down.
		if (input.Strike && realTime < p.RiposteUntil && grounded && p.RiposteTarget >= 0 && p.RiposteTarget < int(enemies.size()) &&
			enemies[std::size_t(p.RiposteTarget)].Standing() && (p.Mode != PlayerMode::Fight || p.Landed))
		{
			const int target = p.RiposteTarget;
			p.RiposteUntil = -1.0f;
			p.RiposteTarget = -1;
			bufferedStrike = false;
			enemies[std::size_t(target)].Hits = std::max(enemies[std::size_t(target)].Hits, 1); // Down for good.
			BeginStrike(target, true);
			p.HardHit = true;
			sounds.PlayAt("crit", p.Position, 0.7f);
			return;
		}

		// A critical strike: strike in rhythm, just after a hit lands.
		const float sinceImpact = p.CritOpen >= 0.0f ? realTime - p.CritOpen : 99.0f;
		const bool inRhythm = sinceImpact > 0.04f && sinceImpact < 0.32f && p.Combo > 0;
		const bool critInput = inRhythm && (input.Crit || input.Strike);

		if (canAct && p.Kind != Player::Move::Hurt)
		{
			if (input.Special != 0)
			{
				BeginSpecial(input.Special);
			}
			else if (input.Stun && fighting)
			{
				BeginStun();
			}
			else if (input.DoubleJump && p.Mode != PlayerMode::Slide && BeginVault(wish))
			{
				// Over a thug's back, or up off a stunned one and down on him.
			}
			else if (input.DoubleJump && fighting && p.Mode != PlayerMode::Slide)
			{
				BeginEvade(wish);
			}
			else if (strikeInput && mashing && input.Strike && (p.Mode != PlayerMode::Fight || p.Landed))
			{
				// Mashing on the stunned thug you are looking at and already hitting: the beatdown.
				// Fast clicks across the crowd (looking from one thug to the next) never start one.
				int dizzy = -1;
				const int aimed = PickTarget(strikeAim, 3.6f, false);

				if (aimed >= 0 && aimed == p.Target && enemies[std::size_t(aimed)].State == EnemyState::Stunned &&
					std::abs(enemies[std::size_t(aimed)].Position.y - p.Position.y) < 1.5f)
				{
					dizzy = aimed;
				}

				if (dizzy >= 0)
				{
					BeginBeatdown(dizzy);
				}
				else
				{
					bufferedStrike = true;
					bufferedCrit = critInput;
					bufferedDirection = strikeAim;
				}
			}
			else if (strikeInput)
			{
				if (p.Mode == PlayerMode::Fight && p.MoveTime < p.MoveImpact + 0.06f)
				{
					// Buffered: the next strike starts the moment this one connects.
					bufferedStrike = true;
					bufferedCrit = bufferedCrit || critInput;
					bufferedDirection = strikeAim;
				}
				else
				{
					bufferedStrike = true;
					bufferedCrit = critInput;
					bufferedDirection = strikeAim;
				}
			}
		}

		if (p.QueuedStrike >= 0 && p.Mode != PlayerMode::Fight)
		{
			// The claw's yank ends in a free hit.
			const int target = p.QueuedStrike;
			p.QueuedStrike = -1;

			if (target < int(enemies.size()) && enemies[std::size_t(target)].Standing())
			{
				BeginStrike(target, false);
			}
		}

		// Start the buffered strike once free (freeflow: right after the last impact).
		const bool free = p.Mode == PlayerMode::Ground || p.Mode == PlayerMode::Slide ||
			(p.Mode == PlayerMode::Fight && p.Landed && p.Kind != Player::Move::Hurt && p.Kind != Player::Move::Special &&
				p.MoveTime >= p.MoveImpact + 0.07f);

		if (bufferedStrike && free)
		{
			bufferedStrike = false;
			const bool crit = bufferedCrit;
			bufferedCrit = false;
			const float reach = p.Freeflow ? 19.0f : 14.0f;
			int target = PickTarget(bufferedDirection, reach, false);

			if (target < 0)
			{
				// A body on the floor and nobody standing close: a ground takedown.
				const int down = NearestEnemy(p.Position, 3.2f, false);

				if (down >= 0 && enemies[std::size_t(down)].State == EnemyState::Down && NearestEnemy(p.Position, 3.5f, true) < 0)
				{
					Enemy& body = enemies[std::size_t(down)];
					p.Mode = PlayerMode::Fight;
					p.Kind = Player::Move::Takedown;
					p.Target = down;
					p.MoveTime = 0.0f;
					p.MoveImpact = GetClip(ClipId::GroundPound).Impact;
					p.MoveLength = 0.8f;
					p.Landed = false;
					p.LungeFrom = p.Position;
					const glm::vec3 to = Flat(body.Position - p.Position);
					p.LungeTo = p.Position + FlatDirection(to, Forward(p.Yaw)) * std::max(0.0f, glm::length(to) - 0.7f);
					p.Yaw = YawOf(FlatDirection(to, Forward(p.Yaw)));
					PlayClip(p, ClipId::GroundPound, 1.0f);
					sounds.PlayAt("whoosh", p.Position, 0.6f);
				}
				else
				{
					BeginStrike(-1, false);
				}
			}
			else
			{
				BeginStrike(target, crit);
			}
		}

		if (p.Mode != PlayerMode::Fight)
		{
			return;
		}

		// The move playing: lunge, land on the impact frame, recover.
		p.MoveTime += dt;

		// The slam: the ground pound times its blow to land as he comes down.
		if (p.Kind == Player::Move::Slam && !p.Landed && p.Action != ClipId::GroundPound && p.MoveTime > p.MoveImpact * 0.58f)
		{
			const Clip& pound = GetClip(ClipId::GroundPound);
			PlayClip(p, ClipId::GroundPound, pound.Impact / std::max(0.05f, p.MoveImpact - p.MoveTime));
		}

		// The counter: his guard hand closes on the swinging wrist and keeps hold of it while
		// the other hand strikes; it lets go as the blow lands.
		if (p.Kind == Player::Move::Counter && p.Target >= 0 && p.Target < int(enemies.size()))
		{
			Enemy& held = enemies[std::size_t(p.Target)];
			const Joint grabbed = AttackJoint(held.Kind, held.Variant);
			const glm::vec3 wrist = JointWorld(held, grabbed);
			p.HandLeft = true; // The left hand holds (a fist, a hook, a kicking ankle); the right strikes.
			const float reach = std::clamp((p.MoveTime - (p.CatchTime - 0.1f)) / 0.1f, 0.0f, 1.0f);
			const float release = std::clamp((p.MoveTime - (p.MoveImpact + 0.02f)) / 0.14f, 0.0f, 1.0f);
			p.HandTarget = wrist;
			p.HandIk = Smooth(reach) * (1.0f - Smooth(release));

			if (!p.Caught && p.MoveTime >= p.CatchTime)
			{
				p.Caught = true;
				sounds.PlayAt("block", wrist, 1.0f);
				Spark(wrist, glm::vec3(1.0f, 0.9f, 0.75f), 8, 2.5f);
				HitStop(0.05f);
				Shake(0.08f);
				// The right hand's strike, timed to land as the move's impact.
				PlayClip(p, ClipId::CrossR, GetClip(ClipId::CrossR).Impact / std::max(0.05f, p.MoveImpact - p.MoveTime));
				Jolt(held, FlatDirection(held.Position - p.Position, Forward(p.Yaw)), 0.5f);
			}
		}

		if (p.PendingClip != ClipId::Count && p.Kind != Player::Move::Strike)
		{
			p.PendingClip = ClipId::Count;
		}
		else if (p.PendingClip != ClipId::Count && p.MoveTime >= p.ClipStart)
		{
			PlayClip(p, p.PendingClip, p.ClipSpeed);
			p.ActionMirror = p.StrikeMirror;
			p.ActionStyle = p.StrikeStyle;
			p.PendingClip = ClipId::Count;
		}

		// Magnetism: a strike keeps homing on its target until the impact, so a thug stepping
		// back mid-lunge is still caught (the lunge end slides with him, never past him).
		if (p.Kind == Player::Move::Strike && !p.Landed && p.Target >= 0 && p.Target < int(enemies.size()) &&
			enemies[std::size_t(p.Target)].Standing())
		{
			const glm::vec3 to = Flat(enemies[std::size_t(p.Target)].Position - p.LungeFrom);
			const float d = glm::length(to);

			if (d > 1e-3f)
			{
				p.LungeTo = p.LungeFrom + to / d * std::max(0.0f, d - 1.0f);
				p.LungeTo.y = p.LungeFrom.y;
				p.Yaw = YawOf(to / d);
			}
		}

		const float arrive = p.Kind == Player::Move::Counter ? p.CatchTime : std::min(p.MoveImpact, p.MoveLength);
		const float lunge = std::min(1.0f, p.MoveTime / std::max(0.01f, arrive));
		const float leapSpan = glm::length(Flat(p.LungeTo - p.LungeFrom));
		// Short steps snap in; a long leap accelerates off the ground and eases into the blow.
		const float shaped = leapSpan > 3.5f ? glm::mix(Smooth(lunge), EaseOut(lunge), 0.35f) : EaseOut(lunge);
		glm::vec3 at = glm::mix(p.LungeFrom, p.LungeTo, shaped);

		if (p.Kind == Player::Move::Evade)
		{
			at = glm::mix(p.LungeFrom, p.LungeTo, Smooth(p.MoveTime / p.MoveLength));
			at.y += std::sin(std::min(1.0f, p.MoveTime / p.MoveLength) * Pi) * (p.Target >= 0 ? 1.5f : 0.3f);
		}
		else if (p.Kind == Player::Move::Vault)
		{
			// Up and over his back in one bound, a hand planted on him at the top.
			const float s = std::min(1.0f, p.MoveTime / p.MoveLength);
			at = glm::mix(p.LungeFrom, p.LungeTo, Smooth(s));
			at.y = glm::mix(p.LungeFrom.y, p.LungeTo.y, s) + std::sin(s * Pi) * 1.75f;
		}
		else if (p.Kind == Player::Move::Slam)
		{
			// Springing off him (up and over), hanging a beat, then driving straight down.
			const float rise = std::min(1.0f, p.MoveTime / (p.MoveImpact * 0.62f));
			const float drop = std::clamp((p.MoveTime - p.MoveImpact * 0.7f) / (p.MoveImpact * 0.3f), 0.0f, 1.0f);
			const glm::vec3 top = p.LungeTo + glm::vec3(0.0f, 3.0f, 0.0f);
			at = p.MoveTime < p.MoveImpact * 0.7f ? glm::mix(p.LungeFrom, top, EaseOut(rise)) : glm::mix(top, p.LungeTo, drop * drop);

			if (p.Landed)
			{
				at = p.LungeTo;
			}
		}
		else if (p.Kind == Player::Move::Special && p.Special == 2)
		{
			at.y += std::sin(std::min(1.0f, p.MoveTime / p.MoveLength) * Pi) * 2.8f; // Leap up to throw.
		}
		else if (p.Kind == Player::Move::Hurt)
		{
			at = glm::mix(p.LungeFrom, p.LungeTo, EaseOut(p.MoveTime / p.MoveLength));
		}

		glm::vec3 wall;
		const float floorY = GroundAt(*city, at.x, at.z, p.LungeFrom.y + 0.6f);
		at.y = std::max(at.y, floorY);

		if (p.Kind != Player::Move::Evade && p.Kind != Player::Move::Vault && p.Kind != Player::Move::Slam &&
			!(p.Kind == Player::Move::Special && p.Special == 2))
		{
			at.y = floorY;

			// A long leap across the crowd flies in an arc.
			const float span = glm::length(Flat(p.LungeTo - p.LungeFrom));

			if ((p.Kind == Player::Move::Strike || p.Kind == Player::Move::Counter || p.Kind == Player::Move::Special) && span > 3.5f && lunge < 1.0f)
			{
				at.y += std::sin(lunge * Pi) * std::min(span * 0.065f, 0.85f); // Flat and fast, not a hop.
			}
		}

		PushOut(*city, at, 0.38f, 1.8f, &wall);
		p.Position = at;

		if (!p.Landed && p.MoveTime >= p.MoveImpact)
		{
			LandPlayerMove();
		}

		// Nine Lives: on to the next in the chain.
		if (p.Kind == Player::Move::Special && p.Special == 4 && p.Landed && p.MoveTime >= p.MoveLength && p.Chain.size() > 1)
		{
			p.Chain.erase(p.Chain.begin());
			const int next = p.Chain.front();

			if (next < int(enemies.size()) && enemies[std::size_t(next)].Alive())
			{
				const glm::vec3 to = Flat(enemies[std::size_t(next)].Position - p.Position);
				const glm::vec3 dir = FlatDirection(to, Forward(p.Yaw));
				p.Target = next;
				p.MoveTime = 0.0f;
				p.Landed = false;
				p.LungeFrom = p.Position;
				p.LungeTo = p.Position + dir * std::max(0.0f, glm::length(to) - 1.0f);
				p.MoveImpact = std::max(0.22f, glm::length(to) / 26.0f);
				p.Yaw = YawOf(dir);
				const ClipId clips[] = { ClipId::DropKick, ClipId::SpinKick, ClipId::UppercutR };
				const ClipId clip = clips[p.Chain.size() % 3];
				PlayClip(p, clip, GetClip(clip).Impact / p.MoveImpact);
				sounds.PlayAt("whoosh", p.Position, 1.0f);
				Kick(0.3f, 3.0f, 0.2f, 0.0f);
				return;
			}
		}

		const bool recovering = p.Landed && (p.Kind == Player::Move::Strike || p.Kind == Player::Move::Counter || p.Kind == Player::Move::Stun) &&
			p.MoveTime > p.MoveImpact + 0.14f;

		if (p.MoveTime >= p.MoveLength || (recovering && glm::length(wish) > 0.5f && !bufferedStrike))
		{
			p.Mode = PlayerMode::Ground;
			p.Velocity = glm::vec3(0.0f);
			p.Kind = Player::Move::Strike;
			p.Target = p.Target; // Kept for the next pick.
		}

		(void)realDt;
	}

	// --- Enemies --------------------------------------------------------------------------------------

	void ManCatGame::ScheduleAttacks(float dt)
	{
		if (activeArena < 0 || arenas[std::size_t(activeArena)] != ArenaState::Active || player.Mode == PlayerMode::Dead)
		{
			return;
		}

		attackClock -= dt;
		int attacking = 0;
		std::vector<int> ready;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const Enemy& e = enemies[i];

			if (e.Arena != activeArena)
			{
				continue;
			}

			// Fetching a chair takes a while and is not a swing yet: it does not hold up the others.
			if (e.State == EnemyState::Approach || e.State == EnemyState::Windup || e.State == EnemyState::Attack || e.State == EnemyState::ChairWindup)
			{
				++attacking;
			}
			else if (e.State == EnemyState::Circling && e.Cooldown <= 0.0f)
			{
				ready.push_back(int(i));
			}
		}

		// Two at a time, three once the combo is long (multi counters).
		int standing = 0;

		for (const Enemy& e : enemies)
		{
			standing += e.Arena == activeArena && e.Standing() ? 1 : 0;
		}

		const int limit = (standing > 12 ? 3 : 2) + (player.Combo >= 12 ? 1 : 0);

		if (attackClock > 0.0f || attacking >= limit || ready.empty())
		{
			return;
		}

		// The nearer of two random picks: attacks come mostly from the thugs close by (short, readable approaches).
		std::uniform_int_distribution<int> any(0, int(ready.size()) - 1);
		int pick = ready[std::size_t(any(random))];
		const int other = ready[std::size_t(any(random))];

		if (glm::length(Flat(enemies[std::size_t(other)].Position - player.Position)) < glm::length(Flat(enemies[std::size_t(pick)].Position - player.Position)))
		{
			pick = other;
		}

		Enemy& e = enemies[std::size_t(pick)];
		attackClock = std::uniform_real_distribution<float>(0.35f, 0.95f)(random) * (player.Combo >= 10 ? 0.75f : 1.0f);

		// Unarmed thugs near a free chair sometimes go for it instead.
		if (e.Kind == Look::Thug && std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < 0.3f)
		{
			for (std::size_t c = 0; c < chairs.size(); ++c)
			{
				Chair& chair = chairs[c];

				if (chair.Arena == e.Arena && chair.Status == Chair::State::Resting && chair.Holder < 0 && glm::length(chair.Position - e.Position) < 12.0f)
				{
					chair.Holder = pick;
					e.Chair = int(c);
					e.State = EnemyState::FetchChair;
					e.Timer = 6.0f;
					return;
				}
			}
		}

		e.State = EnemyState::Approach;
		e.Timer = 3.0f;
	}

	void ManCatGame::UpdateEnemies(float dt, float realDt)
	{
		ScheduleAttacks(dt);

		// The AI and the animation in detail near the hero, less often further away (a thug
		// loitering a block off needs no 60 Hz brain): far ones bank their time and catch up.
		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			Enemy& e = enemies[i];
			const float d = glm::length(Flat(e.Position - player.Position));
			// A body still flying (live ragdoll physics) updates every frame, so it never stutters.
			const bool calm = e.State == EnemyState::Waiting || e.State == EnemyState::Circling || (e.State == EnemyState::Out && !e.Body2);
			const float interval = !calm ? 0.0f : (d > 80.0f ? 0.25f : (d > 40.0f ? 0.1f : (d > 25.0f ? 0.033f : 0.0f)));
			e.LodClock += dt;

			if (e.LodClock + 1e-5f < interval)
			{
				continue;
			}

			const float banked = e.LodClock;
			e.LodClock = 0.0f;
			UpdateEnemy(int(i), std::min(banked, 0.3f));
		}

		UpdateHalos(dt);

		// A thug flung up onto a roof (or down off the plaza) and back on his feet there can never
		// reach the fight: after a few seconds he drops back down to its edge.
		for (Enemy& e : enemies)
		{
			if (!e.Standing() || e.Arena < 0 || e.Arena >= int(city->Arenas.size()) || arenas[std::size_t(e.Arena)] != ArenaState::Active)
			{
				e.Stranded = 0.0f;
				continue;
			}

			const Arena& arena = city->Arenas[std::size_t(e.Arena)];
			e.Stranded = std::abs(e.Position.y - arena.Centre.y) > 3.5f ? e.Stranded + dt : 0.0f;

			if (e.Stranded > 3.0f)
			{
				e.Stranded = 0.0f;
				glm::vec3 out = Flat(e.Position - arena.Centre);
				out = glm::length(out) > 0.1f ? glm::normalize(out) : glm::vec3(1.0f, 0.0f, 0.0f);
				glm::vec3 at = arena.Centre + out * arena.Radius * 0.85f;
				PushOut(*city, at, 0.4f, 1.8f);
				at.y = GroundAt(*city, at.x, at.z, arena.Centre.y + 1.0f);
				e.Position = at;
				e.ShownReady = false; // Cut, no slide across the plaza.
				e.State = EnemyState::Circling;
				e.Cooldown = 1.0f;
				sounds.PlayAt("land", at, 0.6f);
				Dust(at, 0.4f);
			}
		}

		// Keep them apart, and off the hero.
		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			Enemy& a = enemies[i];

			if (!a.Standing())
			{
				continue;
			}

			for (std::size_t j = i + 1; j < enemies.size(); ++j)
			{
				Enemy& b = enemies[j];

				if (!b.Standing())
				{
					continue;
				}

				glm::vec3 d = Flat(a.Position - b.Position);
				const float l = glm::length(d);

				if (l < 1.1f && l > 1e-4f)
				{
					d *= (1.1f - l) * 0.5f / l;
					a.Position += d;
					b.Position -= d;
				}
			}

			if (player.Mode != PlayerMode::Fight)
			{
				glm::vec3 d = Flat(a.Position - player.Position);
				const float l = glm::length(d);

				if (l < 0.95f && l > 1e-4f && std::abs(a.Position.y - player.Position.y) < 1.5f)
				{
					a.Position += d * (0.95f - l) / l;
				}
			}
		}

		(void)realDt;
	}

	namespace
	{
		// A five-pointed star, flat with a little depth (unit radius, in the XY plane).
		Engine::ProceduralMeshes::MeshData MakeStar()
		{
			Engine::ProceduralMeshes::MeshData mesh;
			constexpr float Depth = 0.28f;
			std::array<glm::vec3, 10> rim{};

			for (int i = 0; i < 10; ++i)
			{
				const float a = Pi * 0.5f + float(i) * Pi / 5.0f;
				const float r = i % 2 == 0 ? 1.0f : 0.45f;
				rim[std::size_t(i)] = glm::vec3(std::cos(a) * r, std::sin(a) * r, 0.0f);
			}

			const auto face = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, const glm::vec3& n)
			{
				if (glm::dot(glm::cross(b - a, c - a), n) < 0.0f)
				{
					std::swap(b, c);
				}

				const auto ia = mesh.AddVertex({ a.x, a.y, a.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ib = mesh.AddVertex({ b.x, b.y, b.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ic = mesh.AddVertex({ c.x, c.y, c.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				mesh.AddTriangle(ia, ib, ic);
			};

			const glm::vec3 front(0.0f, 0.0f, Depth * 0.5f);

			for (int i = 0; i < 10; ++i)
			{
				const glm::vec3 a = rim[std::size_t(i)];
				const glm::vec3 b = rim[std::size_t((i + 1) % 10)];
				// Each face is a shallow pyramid (a centre raised off the rim), so it catches light.
				const glm::vec3 nf = glm::normalize(glm::cross(b - a, front - a));
				face(a, b, front, nf.z > 0.0f ? nf : -nf);
				const glm::vec3 nb = glm::normalize(glm::cross(b - a, -front - a));
				face(a, b, -front, nb.z < 0.0f ? nb : -nb);
			}

			return mesh;
		}
	} // namespace

	void ManCatGame::UpdateHalos(float dt)
	{
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		auto& registry = GetRegistry();

		for (Enemy& e : enemies)
		{
			const bool dazed = e.State == EnemyState::Stunned || e.State == EnemyState::Beaten || e.State == EnemyState::Down;
			const bool near = glm::length(Flat(e.Position - player.Position)) < 45.0f;

			// A knockout while dazed sends the stars flying.
			if (e.State == EnemyState::Out && e.Halo > 0.05f && e.HaloBurst < 0.0f)
			{
				e.HaloBurst = 0.0f;
			}

			if (e.HaloBurst >= 0.0f)
			{
				e.HaloBurst += dt;

				if (e.HaloBurst > 0.45f)
				{
					e.HaloBurst = -1.0f;
					e.Halo = 0.0f;
				}
			}
			else
			{
				const float want = dazed && near ? 1.0f : 0.0f;
				e.Halo += (want - e.Halo) * std::min(1.0f, dt * (want > e.Halo ? 9.0f : 6.0f));
			}

			const bool shown = e.Halo > 0.01f || e.HaloBurst >= 0.0f;

			if (!shown && e.Stars[0] == entt::null)
			{
				continue;
			}

			if (shown && e.Stars[0] == entt::null)
			{
				if (!starMesh.IsValid())
				{
					starMesh = render->Meshes->Find("ManCat.Star");

					if (!starMesh.IsValid())
					{
						starMesh = render->Meshes->Register("ManCat.Star", MakeStar());
					}

					starMaterial = Material(*render->Materials, "ManCat.Star", SrgbColor(255, 214, 92), 0.0f, 0.35f, glm::vec3(4.0f, 3.0f, 0.8f));
				}

				for (entt::entity& star : e.Stars)
				{
					MeshSpawn spawn;
					spawn.Name = "Star";
					spawn.Mesh = starMesh;
					spawn.Material = starMaterial;
					spawn.Position = e.Position;
					spawn.Scale = glm::vec3(0.0f);
					spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
					star = SpawnMesh(*this, spawn);
				}
			}

			e.HaloSpin += dt * 9.5f; // Quick: about one and a half turns a second.
			const glm::vec3 head = JointWorld(e, Head);
			const glm::vec3 up = glm::normalize(head - JointWorld(e, Neck) + glm::vec3(0.0f, 0.0001f, 0.0f));
			// The ring sits over the crown, level with the world when he stands, tipped with his
			// head when he lies (always on the head's far side from his body).
			const glm::vec3 ringUp = glm::normalize(glm::mix(glm::vec3(0.0f, 1.0f, 0.0f), up, 0.5f));
			const glm::vec3 centre = head + up * 0.24f;
			const glm::vec3 side = glm::normalize(std::abs(ringUp.y) < 0.95f ? glm::cross(ringUp, glm::vec3(0, 1, 0)) : glm::cross(ringUp, glm::vec3(1, 0, 0)));
			const glm::vec3 other = glm::cross(ringUp, side);
			const float burst = e.HaloBurst >= 0.0f ? e.HaloBurst / 0.45f : 0.0f;
			const float radius = 0.26f + burst * 1.4f;
			const float size = (e.HaloBurst >= 0.0f ? (1.0f - burst) * (1.0f - burst) : Smooth(e.Halo)) * 0.065f;

			for (std::size_t s = 0; s < e.Stars.size(); ++s)
			{
				const entt::entity star = e.Stars[s];

				if (star == entt::null || !registry.valid(star))
				{
					continue;
				}

				if (auto* transform = registry.try_get<Engine::Transform>(star))
				{
					const float a = e.HaloSpin + float(s) * (2.0f * Pi / float(e.Stars.size()));
					const float bob = std::sin(e.HaloSpin * 2.0f + float(s) * 1.7f) * 0.03f;
					const glm::vec3 at = centre + (side * std::cos(a) + other * std::sin(a)) * radius + ringUp * (bob + burst * 0.4f);
					transform->SetPosition(at);
					// Each star faces out from the ring and twirls about its own point.
					const glm::vec3 out = glm::normalize(at - centre + glm::vec3(0.0001f));
					const glm::quat face = glm::quatLookAt(-out, ringUp);
					transform->SetRotation(face * glm::angleAxis(e.HaloSpin * 1.6f + float(s), glm::vec3(0, 0, 1)));
					transform->SetScale(glm::vec3(shown ? size : 0.0f));
				}
			}
		}
	}

	void ManCatGame::UpdateEnemy(int index, float dt)
	{
		Enemy& e = enemies[std::size_t(index)];
		const glm::vec3 toPlayer = Flat(player.Position - e.Position);
		const float distance = glm::length(toPlayer);
		const glm::vec3 dir = distance > 1e-3f ? toPlayer / distance : Forward(e.Yaw);
		const bool playerHere = player.Mode != PlayerMode::Dead;
		e.Timer -= dt;
		e.Cooldown -= dt;
		e.Flinch = std::max(0.0f, e.Flinch - dt * 4.0f);
		glm::vec3 move(0.0f);
		float faceSpeed = 8.0f;

		// Electric sparks crawl over a zapped body.
		if (e.Sparks > 0.0f)
		{
			e.Sparks -= dt;
			e.SparkClock -= dt;

			if (e.SparkClock <= 0.0f && effects)
			{
				e.SparkClock = 0.05f;
				constexpr Joint Points[] = { Head, Chest, Spine, HandL, HandR, ForearmL, ForearmR, ShinL, ShinR, Pelvis };
				const Joint at = Points[std::uniform_int_distribution<int>(0, 9)(random)];
				Engine::SimpleParticle spark;
				spark.Hint = Engine::ParticleHint::Spark;
				spark.Color = { 0.55f, 0.85f, 1.0f, 1.0f };
				spark.Size = 0.04f;
				spark.Velocity = { 0.0f, 1.5f, 0.0f };
				spark.Spread = Pi;
				spark.SpeedVariance = 0.8f;
				spark.Count = 10;
				spark.Lifetime = 0.18f;
				spark.Emissive = 4.0f;
				spark.Seed = std::uint32_t(random());
				const glm::vec3 p = JointWorld(e, at);
				effects->SpawnParticles(spark, { p.x, p.y, p.z });

				if (std::uniform_int_distribution<int>(0, 1)(random) == 0)
				{
					// Little arcs jumping across the body, fading as the charge runs out; now and
					// then one finds the ground.
					const float charge = std::min(1.0f, e.Sparks / 0.8f);
					ArcsOverBody(e, 1, 0.011f, 0.12f, 0.6f + 0.6f * charge);

					if (std::uniform_int_distribution<int>(0, 3)(random) == 0)
					{
						const glm::vec3 ground(p.x + std::uniform_real_distribution<float>(-0.5f, 0.5f)(random), e.Position.y,
							p.z + std::uniform_real_distribution<float>(-0.5f, 0.5f)(random));
						night.Arc(p, ground, 0.01f, std::uint32_t(random()), 0.1f, 0.5f * charge);
					}
				}
			}
		}

		switch (e.State)
		{
		case EnemyState::Out:
		case EnemyState::Down:
		{
			if (e.Body2)
			{
				UpdateRagdoll(e, dt);

				if (e.State == EnemyState::Out && e.Body2)
				{
					// Settled: free the physics and keep the pose, but only once the body truly
					// lies still on something (never frozen mid-flight, however long the flight).
					auto* world = GetPhysicsWorld();
					const glm::vec3 pelvis = glm::vec3(e.RagdollWorld[Pelvis][3]);
					const float floor = GroundAt(*city, pelvis.x, pelvis.z, pelvis.y + 0.3f);
					const bool slow = world && e.Body2->IsValid() && e.Body2->Speed(*world) < 0.35f;
					const bool resting = slow && pelvis.y - floor < 0.9f;
					e.RagdollStill = resting ? e.RagdollStill + dt : 0.0f;

					// Asleep above the ground with nothing under it: wake it so it falls.
					if (slow && !resting && e.RagdollTime > 1.0f && world)
					{
						e.Body2->SetVelocity(*world, glm::vec3(0.0f, -1.5f, 0.0f));
					}

					if ((e.RagdollTime > 2.5f && e.RagdollStill > 0.8f) || e.RagdollTime > 30.0f)
					{
						if (world && e.Body2->IsValid())
						{
							e.Body2->Destroy(*world);
						}

						e.Body2.reset();
						e.PoseFrozen = true;
					}
				}
			}

			if (e.State == EnemyState::Down && e.Timer <= 0.0f)
			{
				EndRagdoll(e);
				e.State = EnemyState::GettingUp;
				e.Timer = GetClip(ClipId::GetUp).Duration;
				e.Health = e.Kind == Look::Ninja ? 4.0f : 3.0f;
				PlayClip(e, ClipId::GetUp, 1.0f);
				AnimateActor(e, dt, IdlePose(e.Time, true), 1.0f);
			}

			return;
		}
		case EnemyState::GettingUp:
			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Circling;
				e.Cooldown = 1.0f;
			}

			break;
		case EnemyState::Waiting:
			if (playerHere && distance < 30.0f && std::abs(player.Position.y - e.Position.y) < 8.0f)
			{
				e.State = EnemyState::Circling;
				e.Cooldown = std::uniform_real_distribution<float>(0.5f, 2.5f)(random);
				e.Orbit = std::atan2(e.Position.z - player.Position.z, e.Position.x - player.Position.x);
				AnnounceArena(e.Arena);
				break;
			}

			// Loitering: strolling round where he stood, now and then stopping to talk.
			e.WanderTimer -= dt;

			if (e.WanderTimer <= 0.0f)
			{
				const float a = std::uniform_real_distribution<float>(0.0f, 2.0f * Pi)(random);
				const float r = std::uniform_real_distribution<float>(0.0f, 2.8f)(random);
				e.Wander = e.Home + glm::vec3(std::cos(a), 0.0f, std::sin(a)) * r;
				e.WanderTimer = std::uniform_real_distribution<float>(3.0f, 7.0f)(random);

				if (std::uniform_int_distribution<int>(0, 3)(random) == 0)
				{
					PlayClip(e, ClipId::Taunt, 0.6f);
				}
			}

			if (const glm::vec3 to = Flat(e.Wander - e.Position); glm::length(to) > 0.5f)
			{
				move = glm::normalize(to) * 1.2f;
			}

			break;
		case EnemyState::Circling:
		{
			if (!playerHere)
			{
				break;
			}

			// Drift round the hero at a respectful distance, as a crowd: each seeks his place on
			// the ring, keeps clear of the others (separation), moves with his neighbours
			// (alignment) and stays with his group (cohesion), so they spread round the hero
			// instead of bunching or jostling.
			e.Orbit += dt * (index % 2 == 0 ? 0.25f : -0.25f);
			const glm::vec3 spot = player.Position + glm::vec3(std::cos(e.Orbit), 0.0f, std::sin(e.Orbit)) * e.Range;
			const glm::vec3 to = Flat(spot - e.Position);
			glm::vec3 seek = glm::length(to) > 0.4f ? glm::normalize(to) * std::min(2.4f, glm::length(to) * 1.5f) : glm::vec3(0.0f);
			glm::vec3 separation(0.0f);
			glm::vec3 alignment(0.0f);
			glm::vec3 centre(0.0f);
			int near = 0;

			for (std::size_t j = 0; j < enemies.size(); ++j)
			{
				const Enemy& other = enemies[j];

				if (int(j) == index || other.Arena != e.Arena || !other.Standing())
				{
					continue;
				}

				const glm::vec3 apart = Flat(e.Position - other.Position);
				const float d = glm::length(apart);

				if (d < 2.4f && d > 1e-3f)
				{
					separation += apart / d * (2.4f - d) * 1.6f;
				}

				if (d < 5.0f)
				{
					alignment += other.Steer;
					centre += other.Position;
					++near;
				}
			}

			if (near > 0)
			{
				alignment = Flat(alignment / float(near) - e.Steer) * 0.25f;
				centre = Flat(centre / float(near) - e.Position) * 0.08f;
			}

			// Spread round the ring: slide the orbit away from crowded spots.
			const glm::vec3 radial = FlatDirection(e.Position - player.Position, Forward(e.Yaw));
			const glm::vec3 tangent(-radial.z, 0.0f, radial.x);
			e.Orbit += glm::dot(separation, tangent) * dt * 0.12f;
			move = seek + separation + alignment + centre;

			if (glm::length(move) > 2.8f)
			{
				move = glm::normalize(move) * 2.8f;
			}

			break;
		}
		case EnemyState::Approach:
			if (!playerHere || e.Timer <= 0.0f)
			{
				e.State = EnemyState::Circling;
				e.Cooldown = 1.0f;
				break;
			}

			// Wind up from a step out (they step in during the windup): a hero who keeps lunging is still reachable.
			if (distance > (e.Kind == Look::BatThug ? 2.7f : 2.3f))
			{
				move = dir * (e.Kind == Look::Ninja ? 6.5f : 5.5f);
			}
			else
			{
				e.State = EnemyState::Windup;
				e.Timer = e.Windup;
				e.Variant = std::uniform_int_distribution<int>(0, AttackVariants(e.Kind) - 1)(random);
				PlayClip(e, WindupClip(e.Kind, e.Variant), GetClip(WindupClip(e.Kind, e.Variant)).Duration / e.Windup, 5.0f);
			}

			break;
		case EnemyState::Windup:
			faceSpeed = 10.0f;

			// Steps in as the swing comes.
			if (distance > 1.6f)
			{
				move = dir * 3.0f;
			}

			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Attack;
				const Clip& clip = GetClip(AttackClip(e.Kind, e.Variant));
				e.Timer = clip.Impact;
				PlayClip(e, AttackClip(e.Kind, e.Variant), 1.0f);
				sounds.PlayAt(e.Kind == Look::BatThug ? "bat_swing" : "whoosh", e.Position, 0.8f);
			}

			break;
		case EnemyState::Attack:
			faceSpeed = 4.0f;

			if (e.Timer <= 0.0f)
			{
				if (playerHere && distance < 2.5f && std::abs(player.Position.y - e.Position.y) < 1.5f)
				{
					if (player.Invulnerable <= 0.0f)
					{
						sounds.PlayAt(e.Kind == Look::BatThug && e.Armed ? "bat_hit" : "punch", player.Position, 1.0f);
					}

					HurtPlayer(EnemyDamage(e.Kind) * (e.Armed || e.Kind != Look::BatThug ? 1.0f : 0.6f), e.Position);
				}

				e.State = EnemyState::Circling;
				e.Cooldown = std::uniform_real_distribution<float>(1.5f, 3.5f)(random);
			}

			break;
		case EnemyState::Stagger:
			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Circling;
				e.Cooldown = std::max(e.Cooldown, 0.8f);
			}

			break;
		case EnemyState::Blocking:
			if (e.Timer <= 0.0f)
			{
				// The riposte: quick, but it shows.
				e.State = EnemyState::Windup;
				e.Timer = 0.42f;
				PlayClip(e, ClipId::NinjaWindup, GetClip(ClipId::NinjaWindup).Duration / 0.42f, 5.0f);
			}

			break;
		case EnemyState::Stunned:
			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Circling;
				e.Zapped = false;
				e.Cooldown = 1.0f;
			}

			break;
		case EnemyState::Beaten:
			// Held up by the blows; dizzy again if the beatdown stops without a finish.
			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Stunned;
				e.Timer = 0.8f;
			}

			break;
		case EnemyState::Frozen:
			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Circling;
				e.Frozen = false;
				SetMaterial(*this, e.Body, materials.Thug);
				sounds.PlayAt("ice_shatter", e.Position, 0.5f);
				Spark(JointWorld(e, Chest), glm::vec3(0.75f, 0.9f, 1.0f), 20, 3.0f);
			}

			break;
		case EnemyState::Yanked:
		{
			const float t = 1.0f - std::max(0.0f, e.Timer) / 0.3f;
			const glm::vec3 end = player.Position - dir * 1.2f;
			e.Position = glm::mix(e.YankFrom, end, Smooth(t));
			e.Position.y = GroundAt(*city, e.Position.x, e.Position.z, std::max(e.YankFrom.y, player.Position.y) + 0.6f);

			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Stagger;
				e.Timer = 0.5f;
				clawTarget = -1;
			}

			break;
		}
		case EnemyState::FetchChair:
		{
			if (e.Chair < 0 || chairs[std::size_t(e.Chair)].Status != Chair::State::Resting || e.Timer <= 0.0f)
			{
				if (e.Chair >= 0)
				{
					chairs[std::size_t(e.Chair)].Holder = -1;
				}

				e.Chair = -1;
				e.State = EnemyState::Circling;
				e.Cooldown = 1.0f;
				break;
			}

			Chair& chair = chairs[std::size_t(e.Chair)];
			const glm::vec3 to = Flat(chair.Position - e.Position);

			if (glm::length(to) > 0.8f)
			{
				move = glm::normalize(to) * 4.5f;
				e.Yaw = TurnToward(e.Yaw, YawOf(to), dt * 8.0f);
				faceSpeed = 0.0f;
			}
			else
			{
				e.State = EnemyState::LiftChair;
				e.Timer = GetClip(ClipId::ChairLift).Duration;
				PlayClip(e, ClipId::ChairLift, 1.0f, 2.0f);
				chair.Status = Chair::State::Carried;
				chair.Holder = index;
			}

			break;
		}
		case EnemyState::LiftChair:
			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::ChairWindup;
				e.Timer = 0.9f;
				PlayClip(e, ClipId::ChairLift, 1.0f, 3.0f);
				e.ActionTime = GetClip(ClipId::ChairLift).Duration;
			}

			break;
		case EnemyState::ChairWindup:
			if (e.Timer <= 0.0f && e.Chair >= 0)
			{
				// Away it goes, at the hero's chest.
				Chair& chair = chairs[std::size_t(e.Chair)];
				const glm::vec3 from = chair.Position;
				const glm::vec3 aim = player.Position + glm::vec3(0.0f, 1.1f, 0.0f) + player.Velocity * 0.4f;
				const float flight = std::max(0.35f, glm::length(aim - from) / 17.0f);
				chair.Velocity = (aim - from) / flight + glm::vec3(0.0f, 0.5f * 9.0f * flight, 0.0f);
				chair.Spin = glm::vec3(std::uniform_real_distribution<float>(-8.0f, 8.0f)(random), 6.0f, 3.0f);
				chair.Status = Chair::State::Thrown;
				chair.Timer = 0.0f;
				e.Chair = -1;
				e.State = EnemyState::ChairThrow;
				e.Timer = GetClip(ClipId::ChairThrow).Duration;
				PlayClip(e, ClipId::ChairThrow, 1.0f);
				sounds.PlayAt("chair_throw", from, 1.0f);
			}
			else if (e.Chair < 0)
			{
				e.State = EnemyState::Circling;
			}

			break;
		case EnemyState::ChairThrow:
			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Circling;
				e.Cooldown = 3.0f;
			}

			break;
		case EnemyState::Dodge:
			move = Forward(e.Yaw + Pi * 0.5f) * (index % 2 == 0 ? 6.0f : -6.0f);
			faceSpeed = 0.0f;

			if (e.Timer <= 0.0f)
			{
				e.State = EnemyState::Circling;
			}

			break;
		default:
			break;
		}

		// Walk (eased, so a shuffling crowd never jitters), collide, stand on the floor, face the hero.
		const bool lazy = e.State == EnemyState::Circling || e.State == EnemyState::Waiting;
		e.Steer += (move - e.Steer) * std::min(1.0f, dt * (lazy ? 5.0f : 12.0f));
		move = e.Steer;
		const glm::vec3 before = e.Position;
		e.Position += move * dt;
		e.Velocity = move;
		e.Speed = glm::length(Flat(move));
		// A blow's knockback slides him over a few frames (his feet do not run with it).
		e.Position += Flat(e.Shove) * dt;
		e.Shove *= std::exp(-11.0f * dt);

		// Held by the wrist: rooted, facing the hand that has him.
		if (e.Caught > 0.0f)
		{
			e.Caught -= dt;
			e.Position = before;
			e.Velocity = glm::vec3(0.0f);
			e.Speed = 0.0f;
			e.Steer = glm::vec3(0.0f);

			if (e.Caught <= 0.0f)
			{
				e.ActionSpeed = 1.0f; // Let go without a blow: the swing plays out.
			}
		}
		PushOut(*city, e.Position, 0.36f, 1.8f);
		e.Position.y = GroundAt(*city, e.Position.x, e.Position.z, e.Position.y + 0.6f);

		if (dt > 0.0f && glm::length(Flat(e.Position - before)) < e.Speed * dt * 0.5f)
		{
			e.Speed = glm::length(Flat(e.Position - before)) / dt; // Walking into a wall.
		}

		if (faceSpeed > 0.0f && playerHere && e.State != EnemyState::Waiting && e.State != EnemyState::Stunned && e.State != EnemyState::Frozen)
		{
			e.Yaw = TurnToward(e.Yaw, YawOf(dir), dt * faceSpeed);
		}
		else if (e.State == EnemyState::Waiting && e.Speed > 0.3f)
		{
			e.Yaw = TurnToward(e.Yaw, YawOf(Flat(move)), dt * 4.0f); // Strolling: facing the way he walks.
		}

		// Eyes on the hero once they know he is there.
		const bool watching = playerHere && e.State != EnemyState::Waiting && e.State != EnemyState::Stunned && e.State != EnemyState::Beaten &&
							  e.State != EnemyState::Frozen && distance < 40.0f;
		e.LookAt = player.Position + glm::vec3(0.0f, 1.5f, 0.0f);
		e.LookWeight += ((watching ? 1.0f : 0.0f) - e.LookWeight) * std::min(1.0f, dt * 4.0f);

		// The pose.
		Pose base;

		if (e.State == EnemyState::Frozen)
		{
			if (!e.PoseFrozen)
			{
				base = FrozenPose();
				e.PoseFrozen = true;
				AnimateActor(e, 0.0f, base, 0.0f);
			}

			return;
		}

		e.PoseFrozen = false;

		if (e.State == EnemyState::Stunned || e.State == EnemyState::Beaten)
		{
			base = DizzyPose(e.Time);

			if (e.Zapped)
			{
				// Shaking with the current.
				base = Add(base, MakePose({ { Chest, std::sin(e.Time * 70.0f) * 6.0f, 0, std::sin(e.Time * 53.0f) * 5.0f },
										   { Head, std::sin(e.Time * 61.0f) * 10.0f, 0, 0 },
										   { ArmL, 30.0f + std::sin(e.Time * 80.0f) * 15.0f, 0, -40 },
										   { ArmR, 30.0f + std::sin(e.Time * 75.0f) * 15.0f, 0, 40 } }),
					1.0f);
			}
		}
		else
		{
			// Standing and walking are one blend on an eased gait (no crossfade restarting each
			// time he shuffles to a stop). Walking: forward, a sidestep with the hips turned and
			// the shoulders square to the hero, or a backpedal.
			const float t = e.Time + float(index) * 0.7f;
			const float gaitWanted = std::clamp((e.Speed - 0.1f) / 1.3f, 0.0f, 1.0f);
			e.Gait += (gaitWanted - e.Gait) * std::min(1.0f, dt * 6.0f);
			const bool guard = e.State != EnemyState::Waiting;
			base = IdlePose(t, guard);
			Pose shift;
			const float sway = std::sin(t * (0.9f + 0.1f * float(index % 4)));
			shift.Rotation[Pelvis] = Euler(0.0f, 4.0f * sway, 3.0f * sway);
			shift.Rotation[Spine] = Euler(0.0f, -3.0f * sway, -2.5f * sway);
			shift.Rotation[ArmL] = Euler(3.0f * std::sin(t * 1.3f), 0.0f, 0.0f);
			shift.Rotation[ArmR] = Euler(3.0f * std::sin(t * 1.1f + 1.0f), 0.0f, 0.0f);
			shift.Offset = glm::vec3(0.025f * sway, 0.0f, 0.0f);
			base = Add(base, shift, 1.0f - e.Gait);

			if (e.Speed > 0.05f || e.Gait > 0.01f)
			{
				const glm::vec3 heading = e.Speed > 0.05f ? Flat(e.Velocity) / e.Speed : Forward(e.Yaw);
				const float side = glm::dot(heading, Right(e.Yaw));
				const float ahead = glm::dot(heading, Forward(e.Yaw));
				const float angle = std::atan2(side, ahead);
				// Backing off: the legs walk backward rather than the hips twisting round.
				const float back = Smooth(std::clamp((std::abs(angle) - 1.7f) / 0.6f, 0.0f, 1.0f));
				const float hipsWanted = glm::mix(std::clamp(angle, -1.0f, 1.0f), std::atan2(-side, -ahead), back) * (e.Speed > 0.05f ? 1.0f : 0.0f);
				e.Hips += (hipsWanted - e.Hips) * std::min(1.0f, dt * 7.0f);
				const float stride = std::min(2.0f, e.Speed / 3.0f);
				// Distance matched, so planted feet stay planted (a cycle is two steps).
				const float cycle = glm::mix(1.2f, 2.4f, std::clamp(e.Speed / 5.5f, 0.0f, 1.0f));
				e.Stride += e.Speed * dt / cycle * 6.2832f * (back > 0.5f ? -1.0f : 1.0f);
				const float turn = std::clamp(-e.Hips * 0.4f, -1.0f, 1.0f) * (1.0f - back);
				Pose walk = StridePose(e.Stride, std::max(0.15f, stride) * glm::mix(1.0f, 0.7f, back), turn);
				const float hipDegrees = -glm::degrees(e.Hips) * 0.8f;
				walk.Rotation[Pelvis] = Euler(0.0f, hipDegrees, 0.0f) * walk.Rotation[Pelvis];
				walk.Rotation[Spine] = Euler(0.0f, -hipDegrees * 0.55f, 0.0f) * walk.Rotation[Spine];
				walk.Rotation[Chest] = Euler(0.0f, -hipDegrees * 0.4f, 0.0f) * walk.Rotation[Chest];
				base = Lerp(base, walk, e.Gait);
			}
		}

		if (e.GetUpBlend > 0.0f)
		{
			e.GetUpBlend = std::max(0.0f, e.GetUpBlend - dt / 0.5f);
		}

		// Crossfades between what he is doing (dazed, walking, standing), never a pop.
		const int key = e.State == EnemyState::Stunned || e.State == EnemyState::Beaten ? 1 : 2;
		SenseFeet(e, e.State != EnemyState::Waiting || glm::length(toPlayer) < 35.0f, dt);
		AnimateActor(e, dt, base, e.State == EnemyState::Waiting ? 0.2f : 1.0f, key, 0.25f);
	}

	// --- Arenas --------------------------------------------------------------------------------------

	void ManCatGame::SpawnArena(int arenaIndex)
	{
		const Arena& arena = city->Arenas[std::size_t(arenaIndex)];
		const int total = arena.Thugs + arena.BatThugs + arena.Ninjas;
		std::uniform_real_distribution<float> jitter(-0.35f, 0.35f);

		for (int n = 0; n < total; ++n)
		{
			Enemy e;
			const Look look = n < arena.Thugs ? Look::Thug : (n < arena.Thugs + arena.BatThugs ? Look::BatThug : Look::Ninja);
			const float angle = float(n) / float(total) * 2.0f * Pi + jitter(random);
			glm::vec3 at = arena.Centre + glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * arena.Radius * (0.45f + 0.15f * float(n % 3));
			at.y = GroundAt(*city, at.x, at.z, arena.Centre.y + 1.0f);
			PushOut(*city, at, 0.4f, 1.8f);
			SpawnActor(e, look, at, YawOf(arena.Centre - at));
			e.Arena = arenaIndex;
			e.State = EnemyState::Waiting;
			e.Armed = look != Look::Thug;
			e.MaxHealth = look == Look::Ninja ? 6.0f : (look == Look::BatThug ? 5.0f : 4.0f);
			e.Health = e.MaxHealth;
			e.Windup = look == Look::Ninja ? 0.5f : (look == Look::BatThug ? 0.85f : 0.75f);
			e.Range = 3.6f + 1.3f * float(n % 5) + 0.4f * float(n % 2);
			e.Time = float(n) * 0.37f;
			e.Home = at;
			e.Wander = at;
			e.WanderTimer = std::uniform_real_distribution<float>(0.0f, 4.0f)(random);
			enemies.push_back(std::move(e));
		}

		for (Chair& chair : chairs)
		{
			if (chair.Arena == arenaIndex)
			{
				chair.Status = Chair::State::Resting;
				chair.Position = chair.Home;
				chair.Velocity = glm::vec3(0.0f);
				chair.Holder = -1;
				chair.Target = -1;
			}
		}

		arenas[std::size_t(arenaIndex)] = ArenaState::Active;

		if (std::size_t(arenaIndex) < arenaAnnounced.size())
		{
			arenaAnnounced[std::size_t(arenaIndex)] = false; // Announced when they notice him.
		}
	}

	void ManCatGame::AnnounceArena(int arenaIndex)
	{
		if (arenaIndex < 0 || std::size_t(arenaIndex) >= arenaAnnounced.size() || arenaAnnounced[std::size_t(arenaIndex)])
		{
			return;
		}

		arenaAnnounced[std::size_t(arenaIndex)] = true;
		const Arena& arena = city->Arenas[std::size_t(arenaIndex)];
		player.FightXp = 0;
		player.FightHits = 0;
		player.FightCounters = 0;
		player.FightCrits = 0;
		player.FightSpecials = 0;
		player.FightGadgets = 0;
		player.FightDamage = 0;
		player.FightMoves.clear();
		char text[96];
		std::snprintf(text, sizeof(text), "%s", arena.Name.c_str());
		arenaText = text;
		arenaBanner = 3.5f;
		sounds.Play("alert", 0.8f);
		pending.push_back({ "meow", 0.6f, 0.6f, player.Position, false });
	}

	void ManCatGame::ClearArena(int arenaIndex)
	{
		// Take the bodies away (out of sight, the arena is free to fill again).
		for (std::size_t i = 0; i < enemies.size();)
		{
			if (enemies[i].Arena == arenaIndex)
			{
				DestroyActor(enemies[i]);
				enemies.erase(enemies.begin() + std::ptrdiff_t(i));

				// Indices past it shift down.
				const auto fix = [&](int& ref)
				{
					if (ref == int(i))
					{
						ref = -1;
					}
					else if (ref > int(i))
					{
						--ref;
					}
				};

				fix(player.Target);
				fix(player.QueuedStrike);
				fix(clawTarget);

				for (int& c : player.Chain)
				{
					fix(c);
				}

				for (int& c : countered)
				{
					fix(c);
				}

				for (Chair& chair : chairs)
				{
					fix(chair.Holder);
					fix(chair.Target);
				}

				for (Projectile& projectile : projectiles)
				{
					fix(projectile.Target);
				}
			}
			else
			{
				++i;
			}
		}

		for (Chair& chair : chairs)
		{
			if (chair.Arena == arenaIndex)
			{
				chair.Status = Chair::State::Resting;
				chair.Position = chair.Home;
				chair.Holder = -1;
			}
		}

		arenas[std::size_t(arenaIndex)] = ArenaState::Empty;
	}

	void ManCatGame::EndFight(int arenaIndex)
	{
		Player& p = player;
		arenas[std::size_t(arenaIndex)] = ArenaState::Cleared;

		if (!clearedOnce[std::size_t(arenaIndex)])
		{
			clearedOnce[std::size_t(arenaIndex)] = 1;
			++clearedCount;
		}

		// The rating: variety of moves counts, like the best freeflow fighters.
		std::vector<ClipId> unique = p.FightMoves;
		std::sort(unique.begin(), unique.end());
		unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
		const int variety = int(unique.size()) * 30;
		const int xp = std::max(0, p.FightXp + p.FightCounters * 25 + p.FightCrits * 20 + p.FightSpecials * 60 + p.FightGadgets * 15 +
				p.BestCombo * 15 + variety - p.FightDamage * 3);
		p.Xp += xp;
		bannerTime = 6.0f;
		sounds.Play("arena_clear", 1.0f);
		pending.push_back({ "meow", 1.2f, 0.8f, p.Position, false });

		// The last thing standing lies down; the hero is a rooftop away from the next fight.
		p.Respawn.Position = p.Position;
		p.Respawn.Yaw = p.Yaw;
		(void)xp;
	}

	void ManCatGame::UpdateArenas()
	{
		int nearest = -1;
		float nearestDistance = 1e9f;

		for (std::size_t a = 0; a < city->Arenas.size(); ++a)
		{
			const Arena& arena = city->Arenas[a];
			const float d = glm::length(glm::vec2(player.Position.x - arena.Centre.x, player.Position.z - arena.Centre.z));

			switch (arenas[a])
			{
			case ArenaState::Empty:
				// Filled while still far off (seen from the rooftops and the air, loitering), and
				// filled again when he comes back.
				if (d < arena.Radius + 120.0f && player.Mode != PlayerMode::Dead)
				{
					SpawnArena(int(a));
				}

				break;
			case ArenaState::Active:
			{
				bool anyAlive = false;

				for (const Enemy& e : enemies)
				{
					if (e.Arena == int(a) && e.Alive())
					{
						anyAlive = true;
						break;
					}
				}

				if (!anyAlive)
				{
					EndFight(int(a));
				}
				else if (d > arena.Radius + 160.0f)
				{
					ClearArena(int(a)); // Left far behind: it resets.
				}

				break;
			}
			case ArenaState::Cleared:
				if (d > arena.Radius + 160.0f)
				{
					arenaAway[a] += 1.0f / 60.0f;
					ClearArena(int(a));
				}

				break;
			}

			// The fight is the nearest crowd that has seen him: one still loitering unaware far
			// off is scenery (no fight music, no fight camera).
			if (arenas[a] == ArenaState::Active && a < arenaAnnounced.size() && arenaAnnounced[a] && d < nearestDistance)
			{
				nearestDistance = d;
				nearest = int(a);
			}
		}

		activeArena = nearest;
	}

	// --- Chairs ----------------------------------------------------------------------------------------

	void ManCatGame::UpdateChairs(float dt)
	{
		auto& registry = GetRegistry();

		for (std::size_t c = 0; c < chairs.size(); ++c)
		{
			Chair& chair = chairs[c];
			bool visible = chair.Status != Chair::State::Broken;

			switch (chair.Status)
			{
			case Chair::State::Resting:
				if (chair.Position.y > GroundAt(*city, chair.Position.x, chair.Position.z, chair.Position.y + 0.5f) + 0.02f)
				{
					chair.Position.y = std::max(GroundAt(*city, chair.Position.x, chair.Position.z, chair.Position.y + 0.5f), chair.Position.y - 6.0f * dt);
				}

				break;
			case Chair::State::Carried:
				if (chair.Holder >= 0 && chair.Holder < int(enemies.size()))
				{
					// Gripped by the seat: picked up the right way up, turned over as it comes up, and
					// held overhead upside down, legs to the sky and the back hanging behind his head.
					// (The chair's origin is the foot of its legs; the seat is 0.46 m up them.)
					const Enemy& holder = enemies[std::size_t(chair.Holder)];
					const glm::vec3 hands = 0.5f * (JointWorld(holder, HandL) + JointWorld(holder, HandR));
					const float lifting = holder.State == EnemyState::LiftChair
						? std::clamp(1.0f - holder.Timer / std::max(0.05f, GetClip(ClipId::ChairLift).Duration), 0.0f, 1.0f)
						: 1.0f;
					const float over = Smooth(std::clamp((lifting - 0.35f) / 0.65f, 0.0f, 1.0f));
					const float yaw = holder.ShownReady ? holder.ShownYaw : holder.Yaw;
					chair.Position = hands + glm::vec3(0.0f, glm::mix(-0.5f, 0.52f, over), 0.0f);
					chair.Rotation = glm::angleAxis(yaw + Pi, glm::vec3(0, 1, 0)) * glm::angleAxis(Pi * over, glm::vec3(1, 0, 0));
				}
				else
				{
					chair.Status = Chair::State::Thrown;
				}

				break;
			case Chair::State::Thrown:
			{
				chair.Timer += dt;
				chair.Velocity.y -= 9.0f * dt;
				chair.Position += chair.Velocity * dt;
				chair.Rotation = glm::normalize(glm::quat(0.0f, chair.Spin * 0.5f * dt) * chair.Rotation + chair.Rotation);
				const glm::vec3 chest = player.Position + glm::vec3(0.0f, 1.1f, 0.0f);

				if (glm::length(chair.Position - chest) < 0.9f && player.Mode != PlayerMode::Dead && glm::length(chair.Velocity) > 5.0f)
				{
					HurtPlayer(16.0f, chair.Position - chair.Velocity);
					chair.Status = Chair::State::Broken;
					sounds.PlayAt("chair_smash", chair.Position, 1.0f);
					Spark(chair.Position, glm::vec3(0.45f, 0.3f, 0.18f), 30, 5.0f);
				}
				else if (chair.Position.y <= GroundAt(*city, chair.Position.x, chair.Position.z, chair.Position.y + 0.3f) + 0.05f)
				{
					if (glm::length(chair.Velocity) > 7.0f)
					{
						chair.Status = Chair::State::Broken;
						sounds.PlayAt("chair_smash", chair.Position, 0.9f);
						Spark(chair.Position, glm::vec3(0.45f, 0.3f, 0.18f), 24, 4.0f);
					}
					else
					{
						chair.Status = Chair::State::Resting;
						chair.Holder = -1;
						chair.Position.y = GroundAt(*city, chair.Position.x, chair.Position.z, chair.Position.y + 0.3f);
						chair.Rotation = glm::angleAxis(glm::eulerAngles(chair.Rotation).y, glm::vec3(0, 1, 0));
					}
				}

				break;
			}
			case Chair::State::Returned:
			{
				chair.Timer += dt;

				if (chair.Target < 0 || chair.Target >= int(enemies.size()) || !enemies[std::size_t(chair.Target)].Alive() || chair.Timer > 2.0f)
				{
					chair.Status = Chair::State::Thrown;
					chair.Velocity = glm::vec3(0.0f, -2.0f, 0.0f);
					break;
				}

				Enemy& target = enemies[std::size_t(chair.Target)];
				const glm::vec3 aim = JointWorld(target, Chest);
				const glm::vec3 to = aim - chair.Position;
				const float d = glm::length(to);
				chair.Velocity = to / std::max(d, 0.01f) * 24.0f;
				chair.Position += chair.Velocity * std::min(dt, d / 24.0f);
				chair.Rotation = glm::normalize(glm::quat(0.0f, glm::vec3(12.0f, 4.0f, 0.0f) * 0.5f * dt) * chair.Rotation + chair.Rotation);

				if (d < 0.7f)
				{
					KnockDown(chair.Target, FlatDirection(to, Forward(target.Yaw)), 10.0f, target.Hits >= 1);
					AddCombo(1, 1);
					chair.Status = Chair::State::Broken;
					sounds.PlayAt("chair_smash", chair.Position, 1.0f);
					Spark(chair.Position, glm::vec3(0.45f, 0.3f, 0.18f), 34, 6.0f);
					HitStop(0.08f);
					Shake(0.3f);
				}

				break;
			}
			case Chair::State::Broken:
				visible = false;
				break;
			}

			if (chair.Entity != entt::null && registry.valid(chair.Entity))
			{
				if (auto* transform = registry.try_get<Engine::Transform>(chair.Entity))
				{
					transform->SetPosition(chair.Position);
					transform->SetRotation(chair.Rotation);
					transform->SetScale(glm::vec3(visible ? 1.0f : 0.0f));
				}
			}
		}
	}

	// --- Gadgets ----------------------------------------------------------------------------------------

	void ManCatGame::FireGadget(Gadget gadget, int target, const glm::vec3& aimPoint)
	{
		auto* render = GetRenderServices();
		const bool drawn = render && render->HasRenderer();
		const int slot = int(gadget);

		if (drawn && gadgetMaterials[std::size_t(slot)] == 0)
		{
			const glm::vec3 colours[] = { glm::vec3(0.0f), { 0.03f, 0.03f, 0.035f }, { 0.5f, 0.5f, 0.52f }, { 0.85f, 0.9f, 1.0f }, { 0.4f, 0.85f, 1.0f },
				{ 0.75f, 0.92f, 1.0f } };
			const glm::vec3 glow[] = { glm::vec3(0.0f), glm::vec3(0.0f), { 0.2f, 0.1f, 0.02f }, { 0.9f, 2.2f, 4.0f }, { 3.0f, 7.0f, 12.0f }, { 0.6f, 1.2f, 1.8f } };
			char name[48];
			std::snprintf(name, sizeof(name), "ManCat.Gadget%d", slot);
			gadgetMaterials[std::size_t(slot)] = Material(*render->Materials, name, colours[slot], gadget == Gadget::Caterang ? 0.8f : 0.3f,
				gadget == Gadget::Zapper ? 0.2f : 0.4f, glow[slot]);
		}

		// -3: only the materials wanted (the held models share them).
		if (target == -3)
		{
			return;
		}

		// -2: a projectile already pushed (the storm) only needs its body drawn.
		const bool storm = target == -2;

		if (!storm)
		{
			if (player.Cooldown[std::size_t(slot)] > 0.0f || player.Mode == PlayerMode::Dead)
			{
				sounds.Play("ui", 0.35f);
				return;
			}

			// Three charges of gel out at most: set them off before placing more.
			if (gadget == Gadget::Gel)
			{
				int out = int(gels.size());

				for (const Projectile& flying : projectiles)
				{
					out += flying.Kind == Gadget::Gel ? 1 : 0;
				}

				if (out >= MaxGels)
				{
					sounds.Play("ui", 0.5f);
					Message("DETONATE THE GEL", 1.2f);
					return;
				}
			}

			// Every gadget is ready again a second after use.
			player.Cooldown[std::size_t(slot)] = 1.0f;
			++player.FightGadgets;
			const glm::vec3 to = Flat(aimPoint - player.Position);

			if (glm::length(to) > 0.1f && player.Mode != PlayerMode::Glide && player.Mode != PlayerMode::Grapple)
			{
				player.Yaw = YawOf(to);
			}

			if (player.Mode == PlayerMode::Ground || player.Mode == PlayerMode::Fight)
			{
				PlayClip(player, gadget == Gadget::Claw || gadget == Gadget::Zapper ? ClipId::Fire : ClipId::Throw, 1.6f);
			}

			Projectile projectile;
			projectile.Kind = gadget;
			projectile.Target = target;
			projectile.Position = JointWorld(player, HandR) + glm::vec3(0.0f, 0.1f, 0.0f);
			const glm::vec3 aim = aimPoint - projectile.Position;
			const float distance = glm::length(aim);
			const glm::vec3 dir = distance > 0.01f ? aim / distance : Forward(player.Yaw);

			switch (gadget)
			{
			case Gadget::Caterang:
				projectile.Velocity = dir * 30.0f;
				projectile.Life = 2.5f;
				sounds.PlayAt("caterang", projectile.Position, 1.0f);
				break;
			case Gadget::Claw:
				projectile.Velocity = dir * 48.0f;
				projectile.Life = 1.0f;
				clawTarget = target;
				sounds.PlayAt("claw_fire", projectile.Position, 1.0f);
				break;
			case Gadget::Gel:
			case Gadget::Ice:
			{
				// Lobbed to land at the aim point.
				const float flight = std::clamp(distance / 16.0f, 0.35f, 1.4f);
				projectile.Lob = true;
				projectile.Velocity = aim / flight + glm::vec3(0.0f, 0.5f * 14.0f * flight, 0.0f);
				projectile.Life = 3.0f;
				sounds.PlayAt("whoosh", projectile.Position, 0.6f);
				break;
			}
			case Gadget::Zapper:
				// A ball of current, crackling as it flies: dead straight along the aim, and on
				// until it hits something (no fading out in mid-air).
				projectile.Velocity = dir * 42.0f;
				projectile.Life = 10.0f; // Gone after ten seconds if it never hits anything.
				sounds.PlayAt("zap", projectile.Position, 0.8f);
				Flash(glm::vec3(0.5f, 0.8f, 1.0f), 0.08f);

				// The muzzle discharges in a spray of short arcs.
				for (int k = 0; k < 3; ++k)
				{
					const glm::vec3 kink(std::uniform_real_distribution<float>(-0.25f, 0.25f)(random), std::uniform_real_distribution<float>(-0.2f, 0.25f)(random),
						std::uniform_real_distribution<float>(-0.25f, 0.25f)(random));
					night.Arc(projectile.Position, projectile.Position + dir * 0.45f + kink, 0.01f, std::uint32_t(random()), 0.1f, 1.2f);
				}
				Kick(0.05f, 0.0f, 0.25f, 0.05f);
				break;
			}

			projectiles.push_back(projectile);
		}

		if (drawn && !projectiles.empty())
		{
			Projectile& projectile = projectiles.back();
			MeshSpawn spawn;
			spawn.Name = "Gadget";
			EnsureGadgetArt();
			// The caterang, the claw and the ice grenade fly as themselves; the gel is a blob
			// and the zap a ball of current.
			const bool model = (gadget == Gadget::Caterang || gadget == Gadget::Claw || gadget == Gadget::Ice) && gadgetMeshes[std::size_t(slot)].IsValid();
			spawn.Mesh = model ? gadgetMeshes[std::size_t(slot)] : render->Meshes->Get(Engine::BuiltinMesh::Sphere);
			spawn.Material = gadgetMaterials[std::size_t(slot)];
			spawn.Position = projectile.Position;
			spawn.Scale = gadget == Gadget::Caterang ? glm::vec3(0.24f)
				: model								 ? glm::vec3(1.3f)
				: gadget == Gadget::Zapper			 ? glm::vec3(0.22f)
													 : glm::vec3(0.16f);
			spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
			projectile.Entity = SpawnMesh(*this, spawn);
		}
	}

	void ManCatGame::UpdateProjectiles(float dt)
	{
		auto& registry = GetRegistry();
		trailClock -= dt;
		const bool trail = trailClock <= 0.0f;

		if (trail)
		{
			trailClock = 0.03f;
		}

		for (std::size_t i = 0; i < projectiles.size();)
		{
			Projectile& projectile = projectiles[i];
			projectile.Life -= dt;
			projectile.Spin += dt * 30.0f;
			bool done = projectile.Life <= 0.0f;
			const bool valid = projectile.Target >= 0 && projectile.Target < int(enemies.size()) && enemies[std::size_t(projectile.Target)].Alive();

			if (projectile.Lob)
			{
				projectile.Velocity.y -= 14.0f * dt;
			}
			else if (valid && projectile.Kind != Gadget::Zapper)
			{
				// Homing (the caterang curves, the claw flies straight at the chest; the zap goes
				// exactly where it was aimed).
				const glm::vec3 aim = JointWorld(enemies[std::size_t(projectile.Target)], Chest) - projectile.Position;
				const float speed = glm::length(projectile.Velocity);
				const glm::vec3 want = glm::normalize(aim) * speed;
				projectile.Velocity += (want - projectile.Velocity) * std::min(1.0f, dt * (projectile.Kind == Gadget::Caterang ? 7.0f : 20.0f));
			}

			const glm::vec3 before = projectile.Position;
			projectile.Position += projectile.Velocity * dt;
			bool struck = false;

			// The zap stops at the first wall in its way (swept, so it never skips through one).
			if (projectile.Kind == Gadget::Zapper && !LineOfSight(*city, before, projectile.Position + glm::normalize(projectile.Velocity) * 0.4f))
			{
				struck = true;
			}

			if (projectile.Kind == Gadget::Zapper)
			{
				// The ball of current: arcs leaping off it every way, turning as it flies, and a
				// tail of current dragged behind.
				const std::uint32_t base = std::uint32_t(i) * 7919u + 17u;

				for (int k = 0; k < 4; ++k)
				{
					const float a = projectile.Spin * 0.37f + float(k) * 1.7f;
					const float b = projectile.Spin * 0.21f + float(k) * 2.3f;
					const glm::vec3 out(std::cos(a) * std::cos(b), std::sin(b), std::sin(a) * std::cos(b));
					night.Current(projectile.Position, projectile.Position + out * 0.34f, 0.012f, base + std::uint32_t(k), 0.9f);
				}

				const float speed = glm::length(projectile.Velocity);

				if (speed > 0.1f)
				{
					night.Current(projectile.Position, projectile.Position - projectile.Velocity / speed * 0.7f, 0.014f, base + 9u, 0.7f);
				}
			}

			if (trail && effects && projectile.Kind == Gadget::Zapper)
			{
				Engine::SimpleParticle crackle;
				crackle.Hint = Engine::ParticleHint::Spark;
				crackle.Color = { 0.5f, 0.85f, 1.0f, 1.0f };
				crackle.Size = 0.035f;
				crackle.Velocity = { 0.0f, 0.0f, 0.0f };
				crackle.Spread = Pi;
				crackle.SpeedVariance = 1.0f;
				crackle.Count = 6;
				crackle.Lifetime = 0.15f;
				crackle.Emissive = 4.0f;
				crackle.Seed = std::uint32_t(random());
				effects->SpawnParticles(crackle, { projectile.Position.x, projectile.Position.y, projectile.Position.z });
			}
			else if (trail && effects && projectile.Kind == Gadget::Gel)
			{
				Engine::SimpleParticle drip;
				drip.Hint = Engine::ParticleHint::Spark;
				drip.Color = { 0.7f, 0.85f, 1.0f, 1.0f };
				drip.Size = 0.03f;
				drip.Count = 2;
				drip.Lifetime = 0.25f;
				drip.Gravity = { 0.0f, -9.0f, 0.0f };
				drip.Emissive = 2.0f;
				drip.Seed = std::uint32_t(random());
				effects->SpawnParticles(drip, { projectile.Position.x, projectile.Position.y, projectile.Position.z });
			}
			else if (trail && effects && projectile.Kind == Gadget::Ice)
			{
				Engine::SimpleParticle frost;
				frost.Hint = Engine::ParticleHint::Magic;
				frost.Color = { 0.7f, 0.9f, 1.0f, 0.8f };
				frost.Size = 0.05f;
				frost.Count = 2;
				frost.Lifetime = 0.3f;
				frost.Emissive = 1.5f;
				frost.Seed = std::uint32_t(random());
				effects->SpawnParticles(frost, { projectile.Position.x, projectile.Position.y, projectile.Position.z });
			}

			// Hits: the target first, then anyone in the way, then the world.
			int hitEnemy = -1;

			for (std::size_t e = 0; e < enemies.size(); ++e)
			{
				if (!enemies[e].Alive() || (projectile.Storm && int(e) != projectile.Target))
				{
					continue;
				}

				// Swept along this frame's flight (a fast zap would skip over a thug between frames).
				const glm::vec3 chest = JointWorld(enemies[e], Chest);
				const glm::vec3 path = projectile.Position - before;
				const float along = glm::clamp(glm::dot(chest - before, path) / std::max(glm::dot(path, path), 1e-6f), 0.0f, 1.0f);
				const float reach = projectile.Lob ? 0.8f : (projectile.Kind == Gadget::Zapper ? 0.75f : 0.6f);

				if (glm::length(chest - (before + path * along)) < reach ||
					(enemies[e].State == EnemyState::Down && glm::length(enemies[e].Position - projectile.Position) < 1.0f))
				{
					hitEnemy = int(e);
					break;
				}
			}

			const float floor = GroundAt(*city, projectile.Position.x, projectile.Position.z, projectile.Position.y + 0.2f);

			if (hitEnemy >= 0)
			{
				GadgetHit(projectile, hitEnemy, projectile.Position);
				done = true;
			}
			else if (struck)
			{
				// Into a wall: the charge bursts over it.
				for (int k = 0; k < 5; ++k)
				{
					const glm::vec3 out(std::uniform_real_distribution<float>(-0.6f, 0.6f)(random), std::uniform_real_distribution<float>(-0.6f, 0.6f)(random),
						std::uniform_real_distribution<float>(-0.6f, 0.6f)(random));
					night.Arc(projectile.Position, projectile.Position + out, 0.012f, std::uint32_t(random()), 0.16f, 1.2f);
				}

				Spark(projectile.Position, glm::vec3(0.5f, 0.85f, 1.0f), 20, 5.0f);
				sounds.PlayAt("zap", projectile.Position, 0.6f);
				done = true;
			}
			else if (projectile.Position.y <= floor + 0.05f)
			{
				if (projectile.Kind == Gadget::Gel)
				{
					StickGel(glm::vec3(projectile.Position.x, floor, projectile.Position.z), glm::vec3(0.0f, 1.0f, 0.0f));
				}
				else if (projectile.Lob)
				{
					Burst(projectile.Kind, glm::vec3(projectile.Position.x, floor + 0.1f, projectile.Position.z));
				}
				else
				{
					Spark(projectile.Position, glm::vec3(0.8f, 0.8f, 0.8f), 8, 3.0f);
				}

				done = true;
			}

			if (projectile.Entity != entt::null && registry.valid(projectile.Entity))
			{
				if (auto* transform = registry.try_get<Engine::Transform>(projectile.Entity))
				{
					transform->SetPosition(projectile.Position);
					const float yaw = YawOf(projectile.Velocity);
					transform->SetRotation(glm::angleAxis(projectile.Kind == Gadget::Caterang ? projectile.Spin : yaw, glm::vec3(0, 1, 0)));

					if (projectile.Kind == Gadget::Zapper)
					{
						// The ball pulses.
						transform->SetScale(glm::vec3(0.18f + 0.06f * std::sin(projectile.Spin * 2.3f)));
					}
				}
			}

			if (done)
			{
				if (projectile.Kind == Gadget::Claw && clawTarget >= 0 && hitEnemy < 0)
				{
					clawTarget = -1;
				}

				if (projectile.Entity != entt::null && registry.valid(projectile.Entity))
				{
					DestroyEntity(projectile.Entity);
				}

				projectiles.erase(projectiles.begin() + std::ptrdiff_t(i));
				continue;
			}

			++i;
		}
	}

	void ManCatGame::GadgetHit(Projectile& projectile, int index, const glm::vec3& at)
	{
		Enemy& e = enemies[std::size_t(index)];
		const glm::vec3 dir = FlatDirection(projectile.Velocity, Forward(player.Yaw));

		if (projectile.Storm)
		{
			// The storm: the downed stay down for good, the standing are knocked flat.
			KnockDown(index, dir, 6.0f, !e.Standing() || e.Hits >= 1);
			sounds.PlayAt("caterang_hit", at, 1.0f);
			Spark(at, glm::vec3(1.0f, 0.9f, 0.7f), 16, 4.0f);
			AddCombo(1, 0);
			return;
		}

		switch (projectile.Kind)
		{
		case Gadget::Caterang:
			if (e.Kind == Look::Ninja && e.Standing() && e.State != EnemyState::Stunned && std::uniform_int_distribution<int>(0, 1)(random) == 0)
			{
				e.State = EnemyState::Dodge;
				e.Timer = 0.3f;
				sounds.PlayAt("whoosh", e.Position, 0.7f);
				break;
			}

			sounds.PlayAt("caterang_hit", at, 1.0f);
			Spark(at, glm::vec3(1.0f, 0.9f, 0.75f), 14, 4.0f);

			if (e.Standing())
			{
				e.State = EnemyState::Stunned;
				e.Timer = 1.2f;
				PlayClip(e, ClipId::Hit, 1.0f);
			}

			AddCombo(1, 1);
			break;
		case Gadget::Claw:
			sounds.PlayAt("claw_yank", at, 1.0f);

			if (e.Standing())
			{
				// Pulled off his feet and across to the hero, who meets him with a hard hit.
				e.State = EnemyState::Yanked;
				e.YankFrom = e.Position;
				e.Timer = 0.3f;
				clawTarget = index;
				PlayClip(e, ClipId::Hit, 0.8f);
				Kick(0.1f, 0.0f, 0.1f, 0.15f);

				if (player.Mode == PlayerMode::Ground || player.Mode == PlayerMode::Slide || (player.Mode == PlayerMode::Fight && player.Landed))
				{
					BeginStrike(index, true, 0.3f);
					player.HardHit = true;
				}
			}
			else
			{
				clawTarget = -1;
			}

			AddCombo(1, 1);
			break;
		case Gadget::Zapper:
			Zap(index);
			break;
		case Gadget::Gel:
			StickGel(glm::vec3(e.Position.x, GroundAt(*city, e.Position.x, e.Position.z, e.Position.y + 0.5f), e.Position.z), glm::vec3(0.0f, 1.0f, 0.0f));
			break;
		case Gadget::Ice:
			Burst(projectile.Kind, at);
			break;
		}

		++player.FightHits;
	}

	void ManCatGame::Burst(Gadget gadget, const glm::vec3& at)
	{
		const float radius = gadget == Gadget::Gel ? 3.8f : 3.2f;

		if (effects)
		{
			Engine::SimpleParticle cloud;
			cloud.Hint = gadget == Gadget::Gel ? Engine::ParticleHint::Smoke : Engine::ParticleHint::Magic;
			cloud.Color = gadget == Gadget::Gel ? std::array<float, 4>{ 0.45f, 0.55f, 0.35f, 0.75f } : std::array<float, 4>{ 0.75f, 0.92f, 1.0f, 0.9f };
			cloud.Size = gadget == Gadget::Gel ? 1.3f : 0.12f;
			cloud.Velocity = { 0.0f, gadget == Gadget::Gel ? 0.6f : 3.0f, 0.0f };
			cloud.Spread = Pi;
			cloud.Area = { radius * 0.5f, 0.4f, radius * 0.5f };
			cloud.Count = gadget == Gadget::Gel ? 40 : 90;
			cloud.Lifetime = gadget == Gadget::Gel ? 3.5f : 0.9f;
			cloud.Drag = 1.5f;
			cloud.Emissive = gadget == Gadget::Ice ? 2.0f : 0.0f;
			cloud.Seed = std::uint32_t(random());
			effects->SpawnParticles(cloud, { at.x, at.y + 0.5f, at.z });
		}

		sounds.PlayAt(gadget == Gadget::Gel ? "spray" : "ice_burst", at, 1.0f);
		Shake(0.15f);
		int caught = 0;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			Enemy& e = enemies[i];

			if (!e.Standing() || glm::length(e.Position - at) > radius)
			{
				continue;
			}

			++caught;

			if (gadget == Gadget::Gel)
			{
				e.State = EnemyState::Stunned;
				e.Timer = 3.0f;
				PlayClip(e, ClipId::Hit, 0.6f);
				pending.push_back({ "grunt", 0.2f + 0.15f * float(caught), 0.7f, e.Position, true });
			}
			else
			{
				e.State = EnemyState::Frozen;
				e.Timer = 4.5f;
				e.Frozen = true;
				e.Action = ClipId::Count;
				SetMaterial(*this, e.Body, materials.Ice);
			}
		}

		if (caught > 0)
		{
			AddCombo(caught, caught);
		}
	}

	void ManCatGame::Zap(int target)
	{
		// The current jumps on to two more nearby.
		std::vector<int> chain{ target };

		for (int link = 0; link < 2; ++link)
		{
			const int next = NearestEnemy(enemies[std::size_t(chain.back())].Position, 5.5f, true, chain.back());

			if (next < 0 || std::find(chain.begin(), chain.end(), next) != chain.end())
			{
				break;
			}

			chain.push_back(next);
		}

		glm::vec3 from = JointWorld(player, HandR);

		for (std::size_t n = 0; n < chain.size(); ++n)
		{
			Enemy& e = enemies[std::size_t(chain[n])];
			const glm::vec3 chest = JointWorld(e, Chest);

			// The bolt leaps on from thug to thug down the chain.
			if (n > 0)
			{
				night.Arc(from, chest, 0.03f, std::uint32_t(random()), 0.3f, 1.6f);
				night.Arc(from, chest, 0.018f, std::uint32_t(random()), 0.22f, 0.9f);
			}

			// A burst of sparks over the whole body, then more crawling over it while it shakes.
			for (Joint joint : { Head, Chest, Pelvis, HandL, HandR, ShinL, ShinR })
			{
				Spark(JointWorld(e, joint), glm::vec3(0.5f, 0.85f, 1.0f), 10, 5.0f);
			}

			// The charge wraps the whole body at once: round the trunk, down the legs, along the arms.
			ArcsOverBody(e, 5, 0.016f, 0.32f, 1.3f);
			e.Sparks = 1.8f;
			e.SparkClock = 0.0f;
			e.Zapped = true;

			if (e.Standing())
			{
				e.State = EnemyState::Stunned;
				e.Timer = 2.2f;
				e.Action = ClipId::Count;
			}

			pending.push_back({ "zap", 0.06f * float(n), 1.0f, chest, true });
			from = chest;
		}

		Flash(glm::vec3(0.45f, 0.75f, 1.0f), 0.22f);
		Kick(0.12f, 0.0f, 0.5f, 0.2f);
		HitStop(0.05f);
		AddCombo(int(chain.size()), int(chain.size()));
	}

	void ManCatGame::ArcsOverBody(const Actor& actor, int count, float width, float life, float intensity)
	{
		// The paths current takes over a person, and how far the surface stands off each joint.
		static constexpr Joint Paths[][8] = {
			{ Head, Neck, Chest, Spine, Pelvis, ThighL, ShinL, FootL },
			{ Head, Neck, Chest, Spine, Pelvis, ThighR, ShinR, FootR },
			{ HandL, ForearmL, ArmL, ShoulderL, ShoulderR, ArmR, ForearmR, HandR },
			{ HandL, ForearmL, ArmL, Chest, Spine, Pelvis, ThighR, ShinR },
			{ HandR, ForearmR, ArmR, Chest, Spine, Pelvis, ThighL, ShinL },
		};
		const auto surface = [](Joint j)
		{
			switch (j)
			{
			case Head: return 0.15f;
			case Neck: return 0.09f;
			case Chest: case Spine: return 0.19f;
			case Pelvis: return 0.17f;
			case ShoulderL: case ShoulderR: return 0.12f;
			case ThighL: case ThighR: return 0.1f;
			case ShinL: case ShinR: case ArmL: case ArmR: return 0.075f;
			default: return 0.06f;
			}
		};
		std::uniform_real_distribution<float> unit(0.0f, 1.0f);

		for (int n = 0; n < count; ++n)
		{
			const auto& path = Paths[std::uniform_int_distribution<int>(0, int(std::size(Paths)) - 1)(random)];
			// A stretch of the path (not always all of it), spiralling round it as it goes.
			const int first = std::uniform_int_distribution<int>(0, 3)(random);
			const int last = std::min(7, first + std::uniform_int_distribution<int>(3, 6)(random));
			float angle = unit(random) * 6.2832f;
			const float twist = (unit(random) - 0.5f) * 3.0f;
			glm::vec3 previous(0.0f);

			for (int k = first; k <= last; ++k)
			{
				const glm::vec3 joint = JointWorld(actor, path[k]);
				const glm::vec3 next = JointWorld(actor, path[std::min(k + 1, 7)]);
				const glm::vec3 back = JointWorld(actor, path[std::max(k - 1, 0)]);
				glm::vec3 axis = next - back;
				axis = glm::length(axis) > 1e-4f ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);
				// Two directions round the bone.
				const glm::vec3 helper = std::abs(axis.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
				const glm::vec3 u = glm::normalize(glm::cross(axis, helper));
				const glm::vec3 v = glm::cross(axis, u);
				angle += twist + (unit(random) - 0.5f) * 1.2f;
				const glm::vec3 point = joint + (u * std::cos(angle) + v * std::sin(angle)) * surface(path[k]) * (1.05f + 0.25f * unit(random));

				if (k > first)
				{
					night.Arc(previous, point, width, std::uint32_t(random()), life * (0.8f + 0.4f * unit(random)), intensity);
				}

				previous = point;
			}
		}
	}

	// --- The beatdown -----------------------------------------------------------------------------------

	void ManCatGame::BeginBeatdown(int target)
	{
		Player& p = player;
		Enemy& e = enemies[std::size_t(target)];
		p.Mode = PlayerMode::Fight;
		p.Kind = Player::Move::Beatdown;
		p.Target = target;
		p.MoveTime = 0.0f;
		p.MoveImpact = 10.0f;
		p.MoveLength = 10.0f;
		p.Landed = true;
		p.BeatHits = 0;
		p.BeatIdle = 0.0f;
		p.LungeFrom = p.LungeTo = p.Position;
		bufferedStrike = false;
		e.State = EnemyState::Beaten;
		e.Timer = 0.8f;
		p.Yaw = YawOf(FlatDirection(e.Position - p.Position, Forward(p.Yaw)));
		p.Invulnerable = std::max(p.Invulnerable, 0.3f);
		sounds.PlayAt("whoosh", p.Position, 0.8f);
		Kick(0.15f, -3.0f, 0.15f, 0.1f);
	}

	// --- Explosive gel ----------------------------------------------------------------------------------

	void ManCatGame::StickGel(const glm::vec3& at, const glm::vec3& normal)
	{
		// Never more than the cap (the gun refuses beyond it; this only guards odd cases).
		if (int(gels.size()) >= MaxGels)
		{
			GelCharge& oldest = gels.front();

			if (oldest.Entity != entt::null && GetRegistry().valid(oldest.Entity))
			{
				DestroyEntity(oldest.Entity);
			}

			if (oldest.Outline != 0)
			{
				if (const auto outline = night.GetOutline())
				{
					outline->Remove(oldest.Outline);
				}
			}

			gels.erase(gels.begin());
		}

		GelCharge gel;
		gel.Position = at + normal * 0.03f;
		gel.Normal = normal;
		auto* render = GetRenderServices();

		if (render && render->HasRenderer())
		{
			MeshSpawn spawn;
			spawn.Name = "Explosive gel";
			spawn.Mesh = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
			spawn.Material = gadgetMaterials[std::size_t(Gadget::Gel)];
			spawn.Position = gel.Position;
			spawn.Scale = glm::vec3(0.0f);
			spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
			gel.Entity = SpawnMesh(*this, spawn);
		}

		gels.push_back(gel);
		sounds.PlayAt("gel_stick", at, 1.0f);
		Spark(at + normal * 0.05f, glm::vec3(0.7f, 0.85f, 1.0f), 10, 2.0f);
	}

	void ManCatGame::UpdateGel(float dt, const Controls& input)
	{
		(void)input;
		auto& registry = GetRegistry();
		const auto outline = night.GetOutline();
		// What the camera looks at: the charge nearest the middle of the screen, if close to it.
		const glm::vec3 ray = glm::normalize(glm::vec3(-std::sin(cameraYaw) * std::cos(cameraPitch), std::sin(cameraPitch), -std::cos(cameraYaw) * std::cos(cameraPitch)));
		gelLooked = -1;
		float bestAngle = 0.2f;

		for (std::size_t i = 0; i < gels.size(); ++i)
		{
			const glm::vec3 to = gels[i].Position - cameraEye;
			const float distance = glm::length(to);

			if (gels[i].Fuse >= 0.0f || distance > 60.0f || distance < 0.1f)
			{
				continue;
			}

			// Wider when close (a charge at your feet is easy to pick).
			const float angle = std::acos(std::clamp(glm::dot(to / distance, ray), -1.0f, 1.0f));
			const float allowed = bestAngle + std::clamp(4.0f / distance, 0.0f, 0.35f);

			if (angle < allowed && angle < bestAngle + 0.35f)
			{
				bestAngle = std::min(angle, bestAngle);
				gelLooked = int(i);
			}
		}

		for (std::size_t i = 0; i < gels.size();)
		{
			GelCharge& gel = gels[i];
			gel.Age += dt;
			gel.Highlighted = int(i) == gelLooked;

			if (gel.Fuse >= 0.0f)
			{
				gel.Fuse -= dt;

				if (gel.Fuse <= 0.0f)
				{
					// Boom: everyone near is thrown, the close ones out cold.
					const glm::vec3 at = gel.Position;

					if (effects)
					{
						auto blast = Engine::VfxDirector::ExplosionDesc::FromPower({ at.x, at.y + 0.3f, at.z }, 3.0f, Engine::VfxDirector::ExplosionStyle::Bright);
						blast.GroundHeight = at.y;
						effects->SpawnExplosion(blast);
					}

					Dust(at, 2.0f);
					sounds.PlayAt("gel_boom", at, 1.0f);
					int thrown = 0;

					for (std::size_t e = 0; e < enemies.size(); ++e)
					{
						Enemy& enemy = enemies[e];
						const glm::vec3 to = enemy.Position - at;
						const float d = glm::length(to);

						if (!enemy.Alive() || d > 4.8f || std::abs(to.y) > 3.0f)
						{
							continue;
						}

						KnockDown(int(e), FlatDirection(to, Forward(player.Yaw)) + glm::vec3(0.0f, 0.8f, 0.0f), 15.0f - d * 1.5f, d < 2.6f || enemy.Hits >= 1);
						++thrown;
					}

					for (Chair& chair : chairs)
					{
						if (chair.Status == Chair::State::Resting && glm::length(chair.Position - at) < 4.0f)
						{
							chair.Status = Chair::State::Thrown;
							chair.Velocity = FlatDirection(chair.Position - at, glm::vec3(1, 0, 0)) * 8.0f + glm::vec3(0.0f, 9.0f, 0.0f);
							chair.Spin = glm::vec3(9.0f, 5.0f, 3.0f);
						}
					}

					if (thrown > 0)
					{
						AddCombo(thrown, thrown);
						++player.FightGadgets;
					}

					const float near = std::clamp(1.0f - glm::length(at - player.Position) / 40.0f, 0.2f, 1.0f);
					Kick(0.5f * near, -6.0f * near, 0.6f * near, 0.7f * near);
					Flash(glm::vec3(1.0f, 0.75f, 0.45f), 0.35f * near);
					HitStop(0.05f);

					if (thrown >= 2)
					{
						SetSlowMotion(0.35f, 0.5f);
					}

					if (gel.Entity != entt::null && registry.valid(gel.Entity))
					{
						DestroyEntity(gel.Entity);
					}

					if (gel.Outline != 0 && outline)
					{
						outline->Remove(gel.Outline);
					}

					gels.erase(gels.begin() + std::ptrdiff_t(i));
					gelLooked = gelLooked == int(i) ? -1 : (gelLooked > int(i) ? gelLooked - 1 : gelLooked);
					continue;
				}
			}

			// The blob spreads as it settles and breathes; looked at (or lit) it glows and swells.
			const float spread = Smooth(gel.Age / 0.15f);
			const float armed = gel.Fuse >= 0.0f ? 1.0f : 0.0f;
			const float pulse = gel.Highlighted || armed > 0.0f ? 0.5f + 0.5f * std::sin(realTime * (armed > 0.0f ? 40.0f : 9.0f)) : 0.0f;

			if (gel.Entity != entt::null && registry.valid(gel.Entity))
			{
				if (auto* transform = registry.try_get<Engine::Transform>(gel.Entity))
				{
					const float size = 0.34f * spread * (1.0f + 0.12f * pulse);
					transform->SetPosition(gel.Position);
					transform->SetScale(glm::vec3(size, 0.07f * spread, size));
				}
			}

			if (outline)
			{
				Engine::Outline::Object object;
				object.Spheres.push_back({ { gel.Position.x, gel.Position.y + 0.02f, gel.Position.z }, 0.36f });
				const float strength = gel.Highlighted || armed > 0.0f ? 0.75f + 0.25f * pulse : 0.3f;
				object.Color = gel.Highlighted || armed > 0.0f ? std::array<float, 4>{ 1.0f, 0.62f, 0.2f, strength } : std::array<float, 4>{ 0.55f, 0.8f, 1.0f, strength };
				object.Width = gel.Highlighted ? 3.0f : 1.5f;
				object.Rim = { object.Color[0], object.Color[1], object.Color[2], gel.Highlighted ? 1.4f : 0.4f };
				object.RimPower = 1.5f;
				object.HiddenOpacity = 0.7f;
				gel.Outline = outline->Set(object, gel.Outline);
			}

			++i;
		}
	}

	void ManCatGame::Detonate(GelCharge& gel)
	{
		if (gel.Fuse >= 0.0f)
		{
			return;
		}

		gel.Fuse = 0.22f;
		sounds.PlayAt("gel_arm", gel.Position, 1.0f);
		sounds.Play("ui", 0.6f);
	}

} // namespace Game::ManCat
