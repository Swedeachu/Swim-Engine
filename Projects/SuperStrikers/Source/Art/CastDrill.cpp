#include "Art/CastDrill.h"

#include <algorithm>
#include <cmath>

namespace SuperStrikers::Art
{

	namespace
	{

		constexpr float R = 0.19f; // A street ball, as Tuning has it.

		struct Trick
		{
			float Length;
			float Side;
			float Lift;
		};

		constexpr std::array<Trick, static_cast<std::size_t>(SkillMove::Count)> Tricks{ {
			{ 0.4f, 0.0f, 0.0f }, { 0.42f, 0.0f, 0.0f }, { 0.36f, 0.0f, 0.0f }, { 0.46f, 0.0f, 0.0f }, { 0.62f, 0.3f, 0.0f },
			{ 0.44f, 0.5f, 0.0f }, { 0.46f, 0.0f, 0.55f }, { 0.80f, 0.0f, 2.3f }, { 0.50f, 0.0f, 0.0f }, { 0.40f, 0.35f, 0.0f },
			{ 0.44f, 0.0f, 0.0f }, { 0.44f, 0.0f, 0.0f }, { 0.46f, 0.0f, 0.7f }, { 0.55f, 0.0f, 0.0f }, { 0.95f, 0.0f, 1.1f }, { 0.62f, 0.0f, 1.9f },
		} };

	} // namespace

	Lasts LengthOf(Action action, int variant)
	{
		switch (action)
		{
		case Action::ShortPass: return { 0.36f, 0.34f };
		case Action::LongPass: return { 0.48f, 0.40f };
		case Action::Shot: return { 0.50f, 0.38f };
		case Action::Finesse: return { 0.50f, 0.40f };
		case Action::Chip: return { 0.44f, 0.38f };
		case Action::Volley: return variant == VolleyScissors ? Lasts{ 0.60f, 0.32f } : variant == VolleyScorpion ? Lasts{ 0.60f, 0.30f } : Lasts{ 0.48f, 0.26f };
		case Action::Header: return variant == HeaderDiving ? Lasts{ 0.62f, 0.34f } : Lasts{ 0.42f, 0.32f };
		case Action::BicycleKick: return { 0.62f, 0.34f };
		case Action::Trap: return { 0.30f, 0.30f };
		case Action::Skill: return { Tricks[static_cast<std::size_t>(std::clamp(variant, 0, static_cast<int>(SkillMove::Count) - 1))].Length, 0.5f };
		case Action::StandTackle: return { 0.44f, 0.38f };
		case Action::SlideTackle: return { 0.86f, 0.25f };
		case Action::BigHit: return { 0.56f, 0.40f };
		case Action::Stumble: return { 0.52f, 0.5f };
		case Action::KnockDown: return { 1.5f, 0.5f };
		case Action::GetUp: return { 0.42f, 0.5f };
		case Action::SuperStrike: return { SuperSwing, SuperContact };
		case Action::Ability: return { 0.62f, 0.55f };
		case Action::UsePower: return { 0.36f, 0.45f };
		case Action::Stunned: return { 1.35f, 0.5f };
		case Action::Frozen: return { 1.5f, 0.5f };
		case Action::Floating: return { 1.9f, 0.5f };
		case Action::KeeperDive: return { 0.85f, 0.35f };
		case Action::KeeperCatch: return { 0.55f, 0.35f };
		case Action::KeeperSmother: return { 0.70f, 0.30f };
		case Action::KeeperThrow: return { 0.50f, 0.55f };
		case Action::KeeperPunt: return { 0.62f, 0.55f };
		case Action::ThrowIn: return { 0.55f, 0.55f };
		case Action::Protest: return { 2.6f, 0.5f };
		case Action::Agony: return { 1.8f, 0.5f };
		case Action::KeeperHold: return { 10.0f, 0.5f, true };
		case Action::ChargeShot: return { 100.0f, 0.5f, true };
		case Action::Celebrate:
		case Action::Dejected:
		case Action::WarmUp: return { 60.0f, 0.5f, true };
		default: return { 1.0f, 0.5f, true };
		}
	}

	int VariantsOf(Action action)
	{
		switch (action)
		{
		case Action::Skill: return static_cast<int>(SkillMove::Count);
		case Action::Ability: return static_cast<int>(AbilityKind::Count);
		case Action::UsePower: return static_cast<int>(PowerUp::Count);
		case Action::KeeperDive:
		case Action::KeeperCatch: return 3;
		case Action::KnockDown: return 2;
		case Action::Volley: return 3;
		case Action::Header: return 2;
		case Action::Celebrate: return CelebrationCount;
		case Action::Dejected: return RageCount;
		case Action::Protest: return ProtestCount;
		case Action::Agony: return AgonyCount;
		case Action::WarmUp: return WarmUpCount;
		default: return 1;
		}
	}

	void DrillAt(const Drill& drill, float time, PlayerView& player, BallView& ball)
	{
		const Lasts lasts = LengthOf(drill.Doing, drill.Variant);
		player = PlayerView{};
		ball = BallView{};
		player.Doing = drill.Doing;
		player.Variant = static_cast<std::uint8_t>(drill.Variant);
		player.ActionLength = lasts.Length;
		player.Contact = lasts.Contact;
		player.ActionTime = lasts.Held ? time : std::min(time, lasts.Length);
		player.RightFoot = drill.RightFoot;
		player.Stamina = drill.Stamina;
		player.Effects = drill.Effects;
		player.Balance = drill.Balance;
		player.HasBall = drill.WithBall;

		if (glm::dot(drill.Blow, drill.Blow) > 0.0f)
		{
			player.Blow = drill.Blow;
			player.BlowAge = time;
			player.BlowPart = static_cast<std::uint8_t>(drill.BlowPart);
		}

		player.Kind = drill.Keeper ? Role::Keeper : Role::Captain;
		player.Heading = WrapAngle(drill.Turning * time);

		// Round a circle, or straight on.
		const float way = drill.Turning * time + drill.Strafe;
		player.Velocity = HeadingVector(way) * drill.Speed;

		if (std::abs(drill.Turning) > 1.0e-3f)
		{
			const float r = drill.Speed / drill.Turning;
			player.Position = Ground(glm::vec2(std::sin(way) - std::sin(drill.Strafe), std::cos(drill.Strafe) - std::cos(way)) * r);
		}
		else
		{
			player.Position = Ground(player.Velocity * time);
		}

		player.Lean = std::clamp(drill.Turning * drill.Speed * 0.018f, -1.0f, 1.0f);
		const float share = Saturate(time / lasts.Length);
		const float contact = lasts.Contact * lasts.Length;
		const float late = std::max(time - contact, 0.0f);
		const glm::vec2 heading = HeadingVector(player.Heading);
		const glm::vec2 right(-heading.y, heading.x);
		const glm::vec2 at = Flat(player.Position);
		ball.Radius = R;
		glm::vec3 foot = Ground(at + heading * 0.42f, R);

		switch (drill.Doing)
		{
		case Action::ShortPass:
		case Action::LongPass:
		case Action::Shot:
		case Action::Finesse:
		case Action::Chip:
		{
			const bool high = drill.Doing == Action::LongPass || drill.Doing == Action::Chip;
			ball.Position = foot + Ground(heading, high ? 0.7f : 0.08f) * (late * (drill.Doing == Action::ShortPass ? 14.0f : 24.0f));
			break;
		}
		case Action::Volley:
		case Action::BicycleKick:
		case Action::Header:
		{
			const bool diving = drill.Doing == Action::Header && drill.Variant == HeaderDiving;
			const bool scissors = drill.Doing == Action::Volley && drill.Variant == VolleyScissors;
			const bool scorpion = drill.Doing == Action::Volley && drill.Variant == VolleyScorpion;
			const float height = diving ? 0.85f : scissors || scorpion ? 1.05f : drill.Doing == Action::Header ? 2.05f : drill.Doing == Action::BicycleKick ? 1.45f : 0.8f;
			const glm::vec3 there = Ground(at + heading * (drill.Doing == Action::BicycleKick ? 0.05f : diving ? 0.95f : scorpion ? -0.3f : 0.35f), height);
			// Off the ground, as the match lets them go.
			const float rise = diving ? 1.5f : scorpion ? 1.4f : scissors ? 2.0f : drill.Doing == Action::BicycleKick ? 2.2f : 0.0f;
			player.Position.y = std::max(rise * time - 7.0f * time * time, 0.0f);
			const float early = std::max(contact - time, 0.0f);
			ball.Velocity = early > 0.0f ? Ground(heading, 0.35f) * -9.0f : glm::vec3(0.0f);
			ball.Position = there + Ground(heading, 0.35f) * (early * 9.0f) + Ground(heading * (drill.Doing == Action::BicycleKick ? -1.0f : 1.0f), 0.05f) * (late * 22.0f);
			break;
		}
		case Action::Trap:
			ball.Position = foot;
			break;
		case Action::Skill:
		{
			const Trick& trick = Tricks[static_cast<std::size_t>(std::clamp(drill.Variant, 0, static_cast<int>(SkillMove::Count) - 1))];
			const float a = Saturate((share - 0.15f) / 0.8f);
			const auto move = static_cast<SkillMove>(drill.Variant);
			float lead = 0.42f;

			if (move == SkillMove::DragBack)
			{
				lead = Mix(0.45f, -0.45f, Saturate((share - 0.1f) / 0.7f));
			}
			else if (move == SkillMove::HeelFlick || move == SkillMove::Rainbow)
			{
				lead = share < 0.2f ? Mix(0.4f, -0.3f, share / 0.2f) : Mix(-0.3f, 0.9f, (share - 0.2f) / 0.8f);
			}

			const float out = move == SkillMove::ElasticoOut ? (share < 0.4f ? -share / 0.4f : Mix(-1.0f, 1.0f, (share - 0.4f) / 0.6f)) : std::sin(share * Pi);
			ball.Position = Ground(at + heading * lead + right * (out * trick.Side * drill.Side), R + trick.Lift * 4.0f * a * (1.0f - a));
			player.Lean = drill.Side;
			player.HasBall = true;
			break;
		}
		case Action::KnockDown:
		{
			const float up = 0.6f;
			player.Velocity = heading * ((drill.Variant == 1 ? 5.0f : -5.0f) * std::max(1.0f - time / 0.9f, 0.0f));
			const float t = std::min(time, 0.9f);
			player.Position = Ground(heading * ((drill.Variant == 1 ? 5.0f : -5.0f) * (t - t * t / 1.8f)), std::max(4.0f * up * (time / 0.5f) * (1.0f - time / 0.5f), 0.0f));
			player.Lean = drill.Side;
			break;
		}
		case Action::Floating:
			player.Position.y = 1.5f * SmoothStep(0.0f, 0.35f, share) * (1.0f - SmoothStep(0.9f, 1.0f, share));
			break;
		case Action::SuperStrike:
			player.Position.y = std::max(0.75f - 7.0f * late * late, 0.0f);
			ball.Position = foot + glm::vec3(0.0f, 0.75f, 0.0f) + Ground(heading, 0.1f) * (late * 34.0f);
			break;
		case Action::SuperCharge:
			player.Position.y = 0.75f * SmoothStep(0.0f, 0.5f, time);
			ball.Position = foot + glm::vec3(0.0f, player.Position.y, 0.0f);
			break;
		case Action::ChargeShot:
			player.Charge = Saturate(time);
			ball.Position = Ground(at + heading * 0.46f, R);
			break;
		case Action::StandTackle:
			ball.Position = Ground(at + heading * 0.62f, R) + Ground(heading, 0.0f) * (late * 4.0f);
			break;
		case Action::KeeperDive:
		{
			const float height = drill.Variant == 0 ? 0.28f : drill.Variant == 1 ? 0.85f : 1.45f;
			const float gone = Saturate(time / contact);
			player.Lean = drill.Side;
			player.Velocity = right * (drill.Side * (time < 0.5f ? 3.4f : 0.0f));
			player.Position = Ground(right * (drill.Side * 3.4f * std::min(time, 0.5f)));
			const glm::vec2 there = right * (drill.Side * (3.4f * contact + 0.75f)) + heading * 0.2f;
			ball.Position = gone < 1.0f ? Ground(there + heading * (contact - time) * 16.0f, height) : Ground(Flat(player.Position) + right * (drill.Side * 0.9f), 0.35f);
			ball.Velocity = gone < 1.0f ? Ground(heading * -16.0f) : glm::vec3(0.0f);
			player.HasBall = gone >= 1.0f;
			break;
		}
		case Action::KeeperCatch:
		{
			const float height = drill.Variant == 0 ? 0.4f : drill.Variant == 1 ? 1.05f : 1.85f;
			ball.Position = time < contact ? Ground(at + heading * (0.4f + (contact - time) * 18.0f), height) : Ground(at + heading * 0.38f, 1.12f);
			ball.Velocity = time < contact ? Ground(heading * -18.0f) : glm::vec3(0.0f);
			player.HasBall = time >= contact;
			break;
		}
		case Action::KeeperSmother:
			ball.Position = Ground(at + heading * (time < contact ? 0.7f : 0.25f), time < contact ? R : 0.35f);
			player.HasBall = time >= contact;
			break;
		case Action::KeeperHold:
			ball.Position = Ground(at + heading * 0.38f, 1.12f);
			player.HasBall = true;
			break;
		case Action::KeeperThrow:
			ball.Position = Ground(at + heading * 0.45f, 1.5f) + Ground(heading, 0.12f) * (late * 18.0f);
			player.HasBall = late <= 0.0f;
			break;
		case Action::KeeperPunt:
			ball.Position = time < contact ? Ground(at + heading * 0.45f, Mix(1.0f, 0.45f, share / lasts.Contact)) : Ground(at + heading * 0.45f, 0.45f) + Ground(heading, 0.9f) * (late * 22.0f);
			break;
		case Action::ThrowInHold:
			ball.Position = Ground(at + heading * 0.05f, 2.05f);
			break;
		case Action::ThrowIn:
			ball.Position = Ground(at + heading * 0.35f, 2.05f) + Ground(heading, 0.15f) * (late * 13.0f);
			break;
		case Action::SetPieceWait:
			ball.Position = Ground(at + heading * 0.9f, R);
			break;
		default:
			if (drill.WithBall)
			{
				// Touched on every third of a second and rolling freely between, a foot after the other.
				const float each = 0.36f;
				const float turns = std::floor(time / each);
				const float share01 = time / each - turns;
				const float lead = 0.40f + (drill.Speed > 0.3f ? 0.10f + 0.035f * drill.Speed : 0.0f) * std::sin(share01 * Pi);
				ball.Position = Ground(at + heading * lead + right * ((static_cast<int>(turns) % 2 == 0 ? 0.08f : -0.08f)), R);
				ball.Velocity = Ground(player.Velocity + heading * (1.2f * std::cos(share01 * Pi)));
				player.TouchAge = drill.Speed > 0.3f ? share01 * each : 10.0f;
				player.RightFoot = drill.Speed > 0.3f ? static_cast<int>(turns) % 2 == 0 : drill.RightFoot;
			}
			else
			{
				ball.Position = { 7.0f, R, 3.0f };
			}

			break;
		}

		if (drill.Doing == Action::Stumble)
		{
			player.Lean = drill.Side;
		}
	}

} // namespace SuperStrikers::Art
