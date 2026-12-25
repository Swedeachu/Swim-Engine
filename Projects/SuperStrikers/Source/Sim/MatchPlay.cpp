#include "Sim/MatchCore.h"
#include "Sim/SkillShapes.h"

namespace SuperStrikers
{

	namespace
	{

		constexpr float BodyRadius = 0.36f;

		glm::vec2 RightOf(const glm::vec2& way) { return { -way.y, way.x }; }

	} // namespace

	float MatchCore::TopSpeed(const Runner& runner, bool sprint) const
	{
		float speed = sprint ? 6.3f + 0.026f * runner.Stats.Pace : 4.7f + 0.008f * runner.Stats.Pace;
		speed *= sprint ? Tune(Slider::SprintSpeed, runner.Team) : std::sqrt(Tune(Slider::SprintSpeed, runner.Team));
		speed *= Mix(0.80f, 1.0f, SmoothStep(0.0f, 0.35f, runner.Stamina)) * runner.Freshness;

		if (Owner == runner.Index)
		{
			speed *= sprint ? 0.89f + 0.0006f * runner.Stats.Technique : 0.97f;
		}

		speed *= runner.Nitro > 0.0f ? 1.32f : 1.0f;
		speed *= runner.Slow > 0.0f ? 0.48f : 1.0f;
		speed *= runner.Chill > 0.0f ? 0.60f : 1.0f;
		speed *= runner.Shock > 0.0f ? 0.75f : 1.0f;
		speed *= runner.Flying > 0.0f ? 1.15f : 1.0f;
		speed *= 1.0f - 0.06f * World.Wet - 0.10f * Setup.Sky.Snow * std::min(Tune(Slider::WetPitch), 2.0f);
		return speed;
	}

	float MatchCore::Evasion(const Runner& runner) const
	{
		if (runner.Flying > 0.0f || runner.Ghost > 0.0f || runner.Iron > 0.0f)
		{
			return 1.0f;
		}

		if (runner.Doing == Action::Skill)
		{
			const SkillShape& shape = ShapeOf(runner.Variant);
			const float share = runner.Time / runner.Length;

			if (share >= shape.From && share <= shape.To)
			{
				// Showing off the same trick again and again gets found out.
				const float stale = runner.SkillRun > 2 ? 0.22f * static_cast<float>(runner.SkillRun - 2) : 0.0f;
				return std::clamp(0.98f - shape.Hard * (1.0f - runner.Stats.Technique * 0.01f) * 0.8f - stale, 0.15f, 0.98f);
			}
		}

		return 0.0f;
	}

	float MatchCore::Pressure(const Runner& runner) const { return Saturate(1.0f - (SpaceAt(runner.Team, runner.At) - 0.7f) / 2.3f); }

	glm::vec3 MatchCore::FootPoint(const Runner& runner) const { return Ground(runner.At + HeadingVector(runner.Heading) * 0.42f, Ball.Radius + runner.Height); }

	void MatchCore::Begin(Runner& runner, Action action, float length, float contact, int variant)
	{
		runner.Doing = action;
		runner.Variant = static_cast<std::uint8_t>(variant);
		runner.Time = 0.0f;
		runner.Length = std::max(length, 0.05f);
		runner.Contact = contact;
		runner.Struck = false;
	}

	void MatchCore::KeepIn(Runner& runner)
	{
		const float edge = Field.Walls ? -BodyRadius : 1.6f;
		const glm::vec2 most(Field.HalfLength + edge, Field.HalfWidth + edge);
		glm::vec2 at = runner.At;
		glm::vec2 normal(0.0f);

		if (Field.Walls && Field.CornerRadius > 0.0f)
		{
			const glm::vec2 corner(Field.HalfLength - Field.CornerRadius, Field.HalfWidth - Field.CornerRadius);
			const glm::vec2 past = glm::abs(at) - corner;

			if (past.x > 0.0f && past.y > 0.0f)
			{
				if (const float out = Length(past) + BodyRadius - Field.CornerRadius; out > 0.0f)
				{
					const glm::vec2 n = Unit(past) * glm::vec2(at.x > 0.0f ? 1.0f : -1.0f, at.y > 0.0f ? 1.0f : -1.0f);
					at -= n * out;
					normal = -n;
				}
			}
		}

		if (std::abs(at.x) > most.x)
		{
			normal = { at.x > 0.0f ? -1.0f : 1.0f, 0.0f };
			at.x = std::clamp(at.x, -most.x, most.x);
		}

		if (std::abs(at.y) > most.y)
		{
			normal = { 0.0f, at.y > 0.0f ? -1.0f : 1.0f };
			at.y = std::clamp(at.y, -most.y, most.y);
		}

		runner.At = at;
		const float into = -glm::dot(runner.Velocity, normal);

		if (into <= 0.0f)
		{
			return;
		}

		if (runner.Doing == Action::KnockDown && Field.Walls && into > 2.6f)
		{
			// Into the boards: it hurts, and they give a little back.
			TellAt(MatchEventKind::WallSlam, Ground(runner.At, 0.8f), runner.Index, -1, Saturate(into / 9.0f));
			runner.Length += 0.30f * Tune(Slider::WallPain) * Tune(Slider::DownTime);
			runner.Velocity += normal * into * 1.35f;
		}
		else
		{
			runner.Velocity += normal * into;
		}
	}

	void MatchCore::Steer(Runner& runner, const Order& order, float dt)
	{
		glm::vec2 move = order.Move;

		if (const float l = Length(move); l > 1.0f)
		{
			move /= l;
		}

		const bool charging = runner.Doing == Action::ChargeShot;
		const bool sprint = order.Sprint && !order.Close && !charging && Length(move) > 0.5f && runner.Stamina > 0.02f;
		float top = TopSpeed(runner, sprint);
		top *= charging ? 0.55f : 1.0f;
		top *= order.Close ? 0.66f : 1.0f;
		top *= runner.Doing == Action::KeeperHold || runner.Doing == Action::Trap ? (runner.Doing == Action::Trap ? 0.85f : 0.55f) : 1.0f;
		glm::vec2 wanted = move * top;
		runner.Wish = wanted;
		runner.Sprinting = sprint;
		runner.Tight = order.Close;

		if (Owner == runner.Index && AtFeet(runner) && Now == Phase::Play)
		{
			// The ball does not follow the player: the player keeps to the ball.
			const glm::vec2 rel = Flat(Ball.Position) + Flat(Ball.Velocity) * 0.10f - runner.At;

			if (Length(move) > 0.15f)
			{
				const glm::vec2 way = Unit(move);
				wanted += RightOf(way) * std::clamp(Cross(way, rel) * 4.5f, -0.42f * top, 0.42f * top);
				const float lead = glm::dot(rel, way);
				wanted -= way * (lead < 0.15f ? top * std::min(0.65f, (0.15f - lead) * 1.3f) : 0.0f);
				wanted += way * (lead > 0.95f && !sprint ? std::min(1.6f, (lead - 0.95f) * 2.5f) : 0.0f);

				// Out of reach and not that way: get to it first, then turn with it.
				const float gap = Length(rel);
				const float after = SmoothStep(0.70f, 1.15f, gap) * SmoothStep(0.95f, 0.45f, lead / std::max(gap, 0.01f));
				const glm::vec2 there = Flat(Ball.Position) + Flat(Ball.Velocity) * std::min(0.45f, 0.10f + 0.16f * gap) - runner.At;
				wanted = glm::mix(wanted, Unit(there, way) * TopSpeed(runner, true), after);
			}
			else if (Length(rel) > 0.60f)
			{
				wanted = Unit(rel) * std::min(top * 0.8f, (Length(rel) - 0.45f) * 6.0f);
			}
		}

		const glm::vec2 change = wanted - runner.Velocity;
		float force = (13.0f + 0.11f * runner.Stats.Agility) * Tune(Slider::Acceleration, runner.Team);
		force *= glm::dot(change, runner.Velocity) < 0.0f ? 1.35f * std::sqrt(Tune(Slider::Agility, runner.Team)) : 1.0f;
		force *= Owner == runner.Index && sprint ? 0.8f : 1.0f;
		force *= runner.Slow > 0.0f ? 0.4f : 1.0f - 0.25f * World.Wet;

		// Off the mark at once, the last of the speed slowly.
		if (const float along = glm::dot(change, runner.Velocity); along > 0.0f)
		{
			force *= Mix(1.35f, 0.70f, Saturate(Length(runner.Velocity) / std::max(top, 1.0f)));
		}

		runner.Balance = std::min(1.0f, runner.Balance + 1.1f * dt);

		// Changing direction costs most when flat out.
		if (const float along = glm::dot(Unit(runner.Velocity), Unit(wanted)); along < 0.7f && Length(runner.Velocity) > 5.5f)
		{
			force *= Mix(0.62f, 1.0f, Saturate(Tune(Slider::Agility, runner.Team) * runner.Stats.Agility * 0.01f - 0.2f));
			runner.Balance -= dt * (along < 0.0f ? 1.9f : 1.3f) * (1.35f - 0.007f * runner.Stats.Agility) * (1.0f + World.Wet);
		}

		const float l = Length(change);
		runner.Velocity += l > force * dt ? change / l * force * dt : change;
		runner.At += runner.Velocity * dt;
		const float speed = Length(runner.Velocity);
		Numbers[static_cast<std::size_t>(runner.Index)].Distance += speed * dt;

		// Where the body faces.
		float face = runner.Heading;
		const glm::vec2 ball = Flat(Ball.Position) - runner.At;
		const bool watch = (order.Close && Owner != runner.Index) || runner.Doing == Action::KeeperReady || (speed < 1.2f && Owner != runner.Index);

		if (runner.Doing == Action::ChargeShot && Length(move) < 0.3f)
		{
			face = HeadingOf(glm::vec2(Field.AttackX(runner.Team), runner.ShotAim) - runner.At);
		}
		else if (watch && Length(ball) > 0.3f)
		{
			face = HeadingOf(ball);
		}
		else if (Length(move) > 0.1f || speed > 1.0f)
		{
			face = HeadingOf(Length(move) > 0.1f ? glm::mix(runner.Velocity, wanted, 0.6f) : runner.Velocity);
		}

		const float before = runner.Heading;
		const float rate = (8.0f + 0.07f * runner.Stats.Agility) * std::sqrt(Tune(Slider::Agility, runner.Team)) * (speed > 6.5f ? 0.75f : 1.0f);
		runner.Heading = TurnToward(runner.Heading, face, rate * dt);
		runner.Lean = Mix(runner.Lean, std::clamp(WrapAngle(runner.Heading - before) / std::max(dt, 1.0e-4f) * speed * 0.018f, -1.0f, 1.0f), std::min(1.0f, 10.0f * dt));

		// Breath, and what is left of the legs.
		const float drain = Tune(Slider::StaminaDrain, runner.Team);

		if (sprint && speed > 5.0f && runner.Nitro <= 0.0f)
		{
			runner.Stamina = std::max(0.0f, runner.Stamina - dt * drain / (9.0f + 0.11f * runner.Stats.Stamina));
			const float match = HalfSeconds() * (Setup.Rules.Halves ? 2.0f : 1.0f);
			runner.Freshness = std::max(0.80f, runner.Freshness - dt * drain / match * 0.35f * (1.3f - 0.008f * runner.Stats.Stamina));
		}
		else
		{
			runner.Stamina = std::min(1.0f, runner.Stamina + dt * (speed < 2.0f ? 0.11f : 0.065f));
		}

		if (runner.Doing == Action::Move || runner.Doing == Action::Jockey)
		{
			const Action now = order.Close && Owner != runner.Index ? Action::Jockey : (runner.Kind == Role::Keeper && Owner != runner.Index && speed < 4.5f && !runner.Upfield ? Action::KeeperReady : Action::Move);

			if (now != runner.Doing)
			{
				runner.Doing = now;
				runner.Time = 0.0f;
				runner.Length = 1.0f;
			}
		}
		else if (runner.Doing == Action::KeeperReady && (speed > 5.0f || Owner == runner.Index))
		{
			runner.Doing = Action::Move;
			runner.Time = 0.0f;
		}
	}

	void MatchCore::StepRunner(Runner& runner, const Order& order, float dt)
	{
		for (float Runner::*left : { &Runner::Nitro, &Runner::Iron, &Runner::Slow, &Runner::Chill, &Runner::HotFoot, &Runner::Flying, &Runner::Ghost, &Runner::Magnet, &Runner::Shock, &Runner::Safe,
				 &Runner::NoTouch, &Runner::Hesitation, &Runner::BumpWait })
		{
			runner.*left = std::max(0.0f, runner.*left - dt);
		}

		runner.LastSkill += dt;
		runner.BlowAge += dt;
		// Longer strides the faster they go.
		runner.Stride += dt * (0.9f + 0.10f * Length(runner.Velocity)) * SmoothStep(0.2f, 1.2f, Length(runner.Velocity));
		runner.Stride -= std::floor(runner.Stride);
		runner.SkillRun = runner.LastSkill > 7.0f ? 0 : runner.SkillRun;
		runner.Time += dt;

		// Up in the air: the king on his wings, or whoever has been thrown.
		if (runner.Flying > 0.0f)
		{
			runner.Height += (2.3f * std::min(1.0f, runner.Flying * 2.5f) - runner.Height) * std::min(1.0f, 7.0f * dt);
			runner.Rise = 0.0f;
		}
		else if (runner.Doing == Action::Floating)
		{
			runner.Height += (1.5f + 0.2f * std::sin(runner.Time * 3.0f) - runner.Height) * std::min(1.0f, 3.5f * dt);
			runner.Rise = 0.0f;
		}
		else if (runner.Height > 0.0f || runner.Rise > 0.0f)
		{
			runner.Rise -= 14.0f * dt;
			runner.Height += runner.Rise * dt;

			if (runner.Height <= 0.0f)
			{
				runner.Height = 0.0f;

				if (runner.Doing == Action::KnockDown && runner.Rise < -2.0f)
				{
					TellAt(MatchEventKind::Fell, Ground(runner.At), runner.Index, -1, Saturate(-runner.Rise / 7.0f));
				}

				runner.Rise = 0.0f;
			}
		}

		const float share = runner.Time / runner.Length;
		const glm::vec2 way = HeadingVector(runner.Heading);

		switch (runner.Doing)
		{
		case Action::Move:
		case Action::Jockey:
		case Action::KeeperReady:
		case Action::ChargeShot:
		case Action::Trap:
			Steer(runner, order, dt);

			if (runner.Doing == Action::Trap && share >= 1.0f)
			{
				runner.Doing = Action::Move;
				runner.Time = 0.0f;
			}

			if (Now == Phase::Play)
			{
				Obey(runner, order);
			}

			break;
		case Action::KeeperHold:
			Steer(runner, order, dt);
			runner.HoldTime += dt;

			if (Now == Phase::Play)
			{
				Obey(runner, order);
			}

			break;
		case Action::ThrowInHold:
		case Action::SetPieceWait:
			runner.Velocity = { 0.0f, 0.0f };

			if (Length(order.Move) > 0.2f)
			{
				runner.Heading = TurnToward(runner.Heading, HeadingOf(order.Move), 5.0f * dt);
			}

			break;
		case Action::ShortPass:
		case Action::LongPass:
		case Action::Shot:
		case Action::Finesse:
		case Action::Chip:
		case Action::Volley:
		case Action::Header:
		case Action::BicycleKick:
		case Action::ThrowIn:
		case Action::KeeperThrow:
		case Action::KeeperPunt:
		{
			if (runner.Struck && Length(order.Move) > 0.2f)
			{
				// Out of the swing and on, wherever the legs are wanted next.
				const glm::vec2 change = order.Move * TopSpeed(runner, false) - runner.Velocity;
				runner.Velocity += Unit(change, { 0.0f, 0.0f }) * std::min(Length(change), 11.0f * dt);
			}
			else
			{
				runner.Velocity *= std::max(0.0f, 1.0f - (runner.Doing == Action::ShortPass ? 1.0f : 2.2f) * dt);
			}

			if (!runner.Struck)
			{
				ReachForBall(runner, dt);
			}

			runner.At += runner.Velocity * dt;

			if (!runner.Struck)
			{
				runner.Heading = TurnToward(runner.Heading, HeadingOf(runner.Plan.Aim - runner.At), 16.0f * dt);
			}

			if (!runner.Struck && share >= runner.Contact && Owner == runner.Index && Now == Phase::Play && AtFeet(runner) && !Meets(runner) && runner.Contact * runner.Length < 0.75f)
			{
				// The ball has run on ahead: one more stride, and then it is hit.
				const float after = runner.Length * (1.0f - runner.Contact);
				const float contact = runner.Contact * runner.Length + dt * 1.5f;
				runner.Length = contact + after;
				runner.Contact = contact / runner.Length;
			}
			else if (!runner.Struck && share >= runner.Contact)
			{
				runner.Struck = true;
				Strike(runner);
			}
			else if (runner.Struck && runner.Height <= 0.0f && Length(order.Move) > 0.2f && Now == Phase::Play
				&& (runner.Doing == Action::ShortPass || runner.Doing == Action::LongPass || runner.Doing == Action::Shot || runner.Doing == Action::Finesse || runner.Doing == Action::Chip)
				&& runner.Time > runner.Contact * runner.Length + (runner.Doing == Action::ShortPass ? 0.10f : 0.19f))
			{
				FinishAction(runner); // No standing about to admire it.
			}

			break;
		}
		case Action::Skill:
			StepSkill(runner, dt);

			// Flicked up, and hit before it comes down.
			if (Now == Phase::Play && Owner == runner.Index && share > 0.35f && Ball.Position.y > Ball.Radius + 0.4f && (order.What == Do::BeginShot || order.What == Do::Shoot || order.What == Do::Finesse))
			{
				Order now = order;
				now.What = Do::Shoot;
				now.Power = std::max(order.Power, 0.6f);
				PlanKick(runner, now, false);
			}

			break;
		case Action::StandTackle:
			runner.Velocity = runner.Way * runner.Pace * std::max(0.0f, 1.0f - share * 1.3f);
			runner.At += runner.Velocity * dt;

			if (!runner.Struck && share >= 0.20f)
			{
				TryTackle(runner);

				if (!runner.Struck && share > 0.66f)
				{
					runner.Struck = true;
					Tell(MatchEventKind::TackleMissed, runner.Index, Owner);
				}
			}

			break;
		case Action::SlideTackle:
			runner.Velocity = runner.Way * runner.Pace * std::max(0.0f, 1.0f - share * (1.25f - 0.35f * World.Wet));
			runner.At += runner.Velocity * dt;

			if (!runner.Struck && share > 0.06f && share < 0.68f)
			{
				StepSlide(runner);
			}

			break;
		case Action::BigHit:
			runner.Velocity = runner.Way * runner.Pace * std::max(0.0f, 1.0f - share * share * 1.2f);
			runner.At += runner.Velocity * dt;

			if (!runner.Struck && share > 0.18f && share < 0.72f)
			{
				TryHit(runner);
			}

			break;
		case Action::Ability:
		case Action::UsePower:
			runner.Velocity *= std::max(0.0f, 1.0f - 4.0f * dt);
			runner.At += runner.Velocity * dt;

			if (!runner.Struck && share >= runner.Contact)
			{
				runner.Struck = true;

				if (runner.Doing == Action::Ability)
				{
					FireAbility(runner);
				}
				else
				{
					FirePower(runner);
				}
			}

			break;
		case Action::KnockDown:
			runner.Velocity *= std::max(0.0f, 1.0f - (runner.Height > 0.01f ? 0.4f : 5.0f) * dt);
			runner.At += runner.Velocity * dt;
			break;
		case Action::KeeperDive:
		case Action::KeeperCatch:
		case Action::KeeperSmother:
			StepDive(runner);
			runner.At += runner.Velocity * dt;
			break;
		case Action::WarmUp:
		case Action::Celebrate:
		case Action::Dejected:
			if (Length(order.Move) > 0.05f)
			{
				Steer(runner, order, dt);
			}
			else
			{
				runner.Velocity *= std::max(0.0f, 1.0f - 5.0f * dt);
				runner.At += runner.Velocity * dt;
			}

			break;
		default:
			runner.Velocity *= std::max(0.0f, 1.0f - 5.0f * dt);
			runner.At += runner.Velocity * dt;
			break;
		}

		KeepIn(runner);

		if (runner.Time >= runner.Length && !runner.Free())
		{
			FinishAction(runner);
		}
	}

	void MatchCore::FinishAction(Runner& runner)
	{
		switch (runner.Doing)
		{
		case Action::KnockDown:
			if (runner.Height <= 0.01f)
			{
				Begin(runner, Action::GetUp, 0.42f * std::min(Tune(Slider::DownTime), 1.5f), 0.5f);
			}

			return;
		case Action::Floating:
			runner.Rise = 0.0f;
			Begin(runner, Action::KnockDown, 0.45f, 0.5f);
			return;
		case Action::KeeperHold:
		case Action::ThrowInHold:
		case Action::SetPieceWait:
		case Action::SuperCharge:
		case Action::Off:
			return;
		case Action::Skill:
		{
			const SkillShape& shape = ShapeOf(runner.Variant);

			if (static_cast<SkillMove>(runner.Variant) == SkillMove::DragBack)
			{
				runner.Heading = WrapAngle(runner.Heading + Pi);
			}

			runner.Velocity = HeadingVector(runner.Heading) * TopSpeed(runner, true) * shape.Boost * 0.85f;
			// Who stood in front and is not there any more?
			int beaten = -1;
			float nearest = 2.4f;
			Each(1 - runner.Team,
				[&](const Runner& other)
				{
					if (const float d = Dist(other.At, runner.At); d < nearest && other.Free() && other.Kind != Role::Keeper && !(runner.FooledBy & (1u << other.Index)))
					{
						nearest = d;
						beaten = other.Index;
					}
				});

			if (beaten >= 0 && Owner == runner.Index)
			{
				Runner& other = R(beaten);
				const float odds = 0.40f + 0.008f * (runner.Stats.Technique - other.Stats.Defending) + 0.15f * shape.Hard - 0.15f * static_cast<float>(std::max(0, runner.SkillRun - 2));

				if (Dice.Chance(odds))
				{
					runner.FooledBy |= 1u << beaten;
					other.Hesitation = 0.55f + 0.4f * shape.Hard;
					other.Velocity *= 0.25f;

					if (Dice.Chance(0.25f + 0.4f * shape.Hard))
					{
						Begin(other, Action::Stumble, 0.55f, 0.5f);
					}

					++Stats[static_cast<std::size_t>(runner.Team)].Skills;
					++Numbers[static_cast<std::size_t>(runner.Index)].Skills;
					Tell(MatchEventKind::SkillBeat, runner.Index, beaten, shape.Hard, runner.Variant);
					AddHype(runner.Team, (0.05f + 0.07f * shape.Hard) / static_cast<float>(1 + std::max(0, runner.SkillRun - 1)));
				}
			}

			break;
		}
		case Action::KeeperDive:
		case Action::KeeperCatch:
		case Action::KeeperSmother:
			if (Owner == runner.Index)
			{
				runner.HoldTime = 0.0f;
				Begin(runner, Action::KeeperHold, 10.0f, 0.5f);
				return;
			}

			if (runner.Doing == Action::KeeperDive)
			{
				Begin(runner, Action::GetUp, 0.45f, 0.5f);
				return;
			}

			break;
		default:
			break;
		}

		runner.Reacting = false;
		Begin(runner, runner.Kind == Role::Keeper && !runner.Upfield ? Action::KeeperReady : Action::Move, 1.0f, 0.5f);
	}

	// Free feet: starts what has been decided.
	void MatchCore::Obey(Runner& runner, const Order& order)
	{
		const bool mine = Owner == runner.Index;
		const glm::vec2 way = HeadingVector(runner.Heading);

		if (runner.Doing == Action::ChargeShot && (!mine || (order.What != Do::BeginShot && order.What != Do::Shoot && order.What != Do::Finesse && order.What != Do::Skill && order.What != Do::Pass)))
		{
			runner.Doing = Action::Move;
			runner.Charge = runner.SuperHold = 0.0f;
		}

		switch (order.What)
		{
		case Do::Pass:
		case Do::Through:
		case Do::Lob:
		case Do::Clear:
		case Do::ChipShot:
		case Do::Shoot:
		case Do::Finesse:
			if (mine)
			{
				PlanKick(runner, order, false);
			}

			break;
		case Do::BeginShot:
			if (mine && runner.Doing != Action::KeeperHold)
			{
				if (runner.Doing != Action::ChargeShot)
				{
					Begin(runner, Action::ChargeShot, 100.0f, 0.5f);
					runner.Charge = 0.0f;
				}

				runner.ShotAim = order.Aim.y;
				runner.ShotHeight = order.Height;
				const float full = ChargeSeconds * Tune(Slider::ChargeTime, runner.Team);
				const float dt = TickSeconds * Tune(Slider::GameSpeed);

				if (runner.Charge < 1.0f)
				{
					runner.Charge = std::min(1.0f, runner.Charge + dt / full * (SuperReady(runner) ? 1.5f : 1.0f));
				}
				else
				{
					runner.SuperHold += dt;

					if (SuperReady(runner) && runner.SuperHold > 0.20f * Tune(Slider::ChargeTime, runner.Team))
					{
						BeginSuper(runner);
					}
				}
			}

			break;
		case Do::Skill:
			if (mine && runner.Doing != Action::KeeperHold)
			{
				BeginSkill(runner, order.Move1);
				runner.Lean = order.Aim.x;
			}

			break;
		case Do::Tackle:
			if (!mine && runner.Hesitation <= 0.0f)
			{
				const int man = order.Target >= 0 ? order.Target : Owner;
				const glm::vec2 to = Flat(Ball.Position) - runner.At;
				runner.Way = Length(to) < 2.6f || man < 0 ? Unit(to, way) : way;
				runner.Heading = HeadingOf(runner.Way);
				// Where the ball is going to be when the leg is out.
				const glm::vec2 then = Flat(Ball.Position) + Flat(Ball.Velocity) * 0.14f - runner.At;
				runner.Way = Length(to) < 2.6f ? Unit(then, runner.Way) : runner.Way;
				runner.Heading = HeadingOf(runner.Way);
				runner.Pace = std::clamp(std::max(Length(runner.Velocity), (Length(then) - 0.7f) / 0.17f), 5.2f, 8.4f);
				Begin(runner, Action::StandTackle, 0.44f, 0.38f);
			}

			break;
		case Do::Slide:
			if (!mine && runner.Hesitation <= 0.0f)
			{
				runner.Way = Length(order.Aim) > 0.1f ? Unit(order.Aim) : way;
				runner.Heading = HeadingOf(runner.Way);
				runner.Pace = std::clamp(Length(runner.Velocity) + 2.6f, 7.2f, 11.0f);
				Begin(runner, Action::SlideTackle, 0.86f, 0.25f);
				TellAt(MatchEventKind::SlideStart, Ground(runner.At), runner.Index);
			}

			break;
		case Do::Hit:
			if (!mine && runner.Hesitation <= 0.0f)
			{
				glm::vec2 to = Length(order.Aim) > 0.1f ? Unit(order.Aim) : way;

				if (order.Target >= 0)
				{
					const Runner& man = R(order.Target);
					to = Unit(man.At + man.Velocity * 0.18f - runner.At, way);
				}

				runner.Way = to;
				runner.Heading = HeadingOf(to);
				runner.Pace = std::clamp(Length(runner.Velocity) + 2.2f, 7.0f, 11.0f);
				Begin(runner, Action::BigHit, 0.56f, 0.4f);
			}

			break;
		case Do::UsePower:
			UsePower(runner);
			break;
		case Do::UseAbility:
			UseAbility(runner);
			break;
		default:
			break;
		}
	}

	void MatchCore::PlanKick(Runner& runner, const Order& order, bool firstTime, float in)
	{
		Kick& plan = runner.Plan;
		plan = { order.What, order.Target, order.Aim, order.Height, order.Power, firstTime, order.Lofted, order.Acrobatic, order.Exact, order.Pace };
		const bool hands = runner.Doing == Action::KeeperHold;
		// As high as it will be when the foot, or the head, gets there.
		const float high = (firstTime && Owner < 0 ? Path.At(PathAge + (in > 0.0f ? in : 0.14f)).y : Ball.Position.y) - Ball.Radius;
		const float speed = firstTime ? 0.72f : 1.0f; // Less time to think, less swing.
		const glm::vec2 aim = order.Aim - runner.At;
		const float side = Cross(HeadingVector(runner.Heading), Flat(Ball.Position) - runner.At);
		runner.RightFoot = std::abs(side) > 0.10f ? side >= 0.0f : Dice.Chance(0.72f);
		runner.Doing = Action::Move;

		if (hands)
		{
			const float d = Length(aim);
			const bool punt = order.What == Do::Clear || order.What == Do::Shoot || (order.What == Do::Lob && d > 17.0f);
			Begin(runner, punt ? Action::KeeperPunt : Action::KeeperThrow, punt ? 0.62f : 0.50f, 0.55f);
			return;
		}

		const bool shot = order.What == Do::Shoot || order.What == Do::Finesse || order.What == Do::ChipShot;

		const float facing = glm::dot(HeadingVector(runner.Heading), Unit(aim));

		if (high > (order.Acrobatic ? 0.45f : 1.45f) && order.Acrobatic)
		{
			// The hard way: whichever of them this ball asks for.
			plan.What = shot ? Do::Shoot : plan.What;
			const glm::vec2 ball = Flat(firstTime && Owner < 0 ? Path.At(PathAge + (in > 0.0f ? in : 0.14f)) : Ball.Position) - runner.At;
			const float lead = glm::dot(ball, Unit(aim));

			if (facing < -0.25f && high > 0.8f)
			{
				Begin(runner, Action::BicycleKick, 0.66f, 0.32f);
				runner.Rise = 2.2f;
			}
			else if (lead < -0.15f && high < 1.7f)
			{
				Begin(runner, Action::Volley, 0.60f, 0.30f, VolleyScorpion);
				runner.Rise = 1.4f;
			}
			else if (lead > 0.75f && high < 1.6f)
			{
				Begin(runner, Action::Header, 0.62f, 0.34f, HeaderDiving);
				runner.Rise = 1.5f;
				runner.Velocity += Unit(aim) * 2.4f;
			}
			else
			{
				Begin(runner, high > 1.75f ? Action::BicycleKick : Action::Volley, 0.60f, 0.32f, high > 1.75f ? 0 : VolleyScissors);
				runner.Rise = high > 0.9f ? 2.0f : 1.0f;
			}
		}
		else if (high > 1.45f)
		{
			// Back to goal and high enough: over the head, if there is the nerve for it.
			const bool away = shot && facing < -0.15f && high < 2.0f && runner.Stats.Technique > 60.0f && Setup.Controls[static_cast<std::size_t>(runner.Team)] != Control::Person;
			Begin(runner, away ? Action::BicycleKick : Action::Header, away ? 0.62f : 0.42f, away ? 0.34f : 0.32f);
			runner.Rise = high > 1.75f ? 2.6f : 0.0f;
		}
		else if (high > 0.32f && order.What != Do::Pass)
		{
			Begin(runner, Action::Volley, 0.48f, 0.26f);
		}
		else if (order.What == Do::Pass || (order.What == Do::Through && !order.Lofted))
		{
			Begin(runner, Action::ShortPass, 0.36f * speed, 0.34f);
		}
		else if (order.What == Do::Lob || order.What == Do::Clear || order.What == Do::Through)
		{
			Begin(runner, Action::LongPass, 0.48f * speed, 0.40f);
		}
		else if (order.What == Do::Finesse)
		{
			Begin(runner, Action::Finesse, 0.50f * speed, 0.40f);
		}
		else if (order.What == Do::ChipShot)
		{
			Begin(runner, Action::Chip, 0.44f * speed, 0.38f);
		}
		else
		{
			// A shot already wound up only has to come down.
			Begin(runner, Action::Shot, (runner.Charge > 0.3f ? 0.42f : 0.50f) * speed, runner.Charge > 0.3f ? 0.26f : 0.38f);
		}

		runner.Plan.Power = std::max(order.Power, runner.Charge);

		if (in > 0.0f)
		{
			// The swing is timed to the ball, not the ball to the swing.
			const float after = runner.Length * (1.0f - runner.Contact);
			const float contact = std::max(in, 0.08f);
			runner.Length = contact + after;
			runner.Contact = contact / runner.Length;
		}
		else if (Owner == runner.Index && Now == Phase::Play)
		{
			// Run a little ahead of the feet: the swing waits until they are there.
			const float gap = Dist(Flat(Ball.Position), runner.At);
			const float wait = std::clamp((gap - 0.75f) / 5.0f, 0.0f, 0.34f);
			const float contact = runner.Contact * runner.Length + wait;
			runner.Length += wait;
			runner.Contact = contact / runner.Length;
		}

		// A jump goes as high as this ball needs and is at its height there when the ball is.
		if (runner.Height <= 0.0f && (runner.Doing == Action::Header || runner.Doing == Action::BicycleKick || runner.Doing == Action::Volley))
		{
			const float left = std::max(runner.Contact * runner.Length, 0.08f);
			const float at = firstTime && Owner < 0 ? Path.At(PathAge + left).y : Ball.Position.y + Ball.Velocity.y * left - 0.5f * World.Gravity * left * left;
			const float up = std::clamp(at - Middle(runner), 0.0f, 0.95f);
			const bool leaps = runner.Doing == Action::BicycleKick || (runner.Doing != Action::Header && runner.Variant != 0) || (runner.Doing == Action::Header && runner.Variant == HeaderDiving);
			runner.Rise = std::min(up > 0.03f ? up / left + 7.0f * left : (leaps ? 7.0f * left : 0.0f), 5.6f);
		}
	}

	float MatchCore::Middle(const Runner& runner) const
	{
		switch (runner.Doing)
		{
		case Action::Header:
			return runner.Variant == HeaderDiving ? 0.85f : BrowHeight;
		case Action::BicycleKick:
			return 1.45f;
		case Action::Volley:
			return runner.Variant == 0 ? 0.55f : (runner.Variant == VolleyScorpion ? 0.95f : 0.95f);
		default:
			return Ball.Radius;
		}
	}

	bool MatchCore::Meets(const Runner& runner) const
	{
		const float away = Dist(Flat(Ball.Position), runner.At);
		const float high = Ball.Position.y - runner.Height - Middle(runner);

		switch (runner.Doing)
		{
		case Action::Header:
			// With the head or not at all.
			return runner.Variant == HeaderDiving ? away < 1.25f && std::abs(high) < 0.42f + Ball.Radius : away < 0.62f + Ball.Radius && std::abs(high) < 0.20f + Ball.Radius;
		case Action::BicycleKick:
			return away < 0.95f && high > -0.65f && high < 0.45f;
		case Action::Volley:
			return away < 1.10f && high > -0.65f && high < 0.60f;
		case Action::ThrowIn:
		case Action::KeeperThrow:
		case Action::KeeperPunt:
			return true;
		default:
			return away < 1.05f + Ball.Radius - BallRadius && Ball.Position.y - runner.Height < 0.85f + Ball.Radius;
		}
	}

	bool MatchCore::FindContact(const Runner& runner, bool acrobatic, float& in) const
	{
		if (Path.Count == 0 || Owner >= 0)
		{
			return false;
		}

		float least = 1.0e9f;

		for (float t = 0.10f; t <= 0.52f; t += TickSeconds)
		{
			const glm::vec3 at = Path.At(PathAge + t);
			const float high = at.y - Ball.Radius;

			if (high > (acrobatic ? 2.35f : 2.45f))
			{
				continue;
			}

			// What momentum does not do, the legs have to, in what time there is.
			const float lack = Dist(Flat(at), runner.At + runner.Velocity * t);
			const float can = 0.45f + 2.2f * t + 6.0f * t * t;

			if (lack > can)
			{
				continue;
			}

			// Rather soon, on the ground or at head height; the chest is no place to hit it from.
			float cost = t + 0.25f * lack / can;
			cost += high > 1.05f && high < 1.45f ? 0.30f : 0.0f;
			cost += high > 0.30f && high <= 1.05f && !acrobatic ? 0.05f : 0.0f;
			cost += acrobatic && high < 0.45f ? 0.35f : 0.0f;

			if (cost < least)
			{
				least = cost;
				in = t;
			}
		}

		return least < 1.0e8f;
	}

	// How far behind the ball, along the way it is to go, this one is met best. Below 0: past it.
	static float StandOff(const Runner& runner)
	{
		switch (runner.Doing)
		{
		case Action::Volley:
			return runner.Variant == VolleyScorpion ? -0.30f : 0.40f;
		case Action::Header:
			return runner.Variant == HeaderDiving ? 0.95f : 0.40f;
		case Action::BicycleKick:
			return 0.05f;
		default:
			return 0.40f;
		}
	}

	// The last step before a kick puts the standing foot beside the ball.
	void MatchCore::ReachForBall(Runner& runner, float dt)
	{
		const bool set = Now != Phase::Play || (Owner >= 0 && Owner != runner.Index) || runner.Doing == Action::ThrowIn || runner.Doing == Action::KeeperThrow || runner.Doing == Action::KeeperPunt;

		if (set)
		{
			return;
		}

		const float left = std::max(runner.Contact * runner.Length - runner.Time, 0.03f);
		const glm::vec2 ball = Flat(Owner < 0 && Path.Count > 0 ? Path.At(PathAge + left) : Ball.Position + Ball.Velocity * left);
		const glm::vec2 aim = Unit(runner.Plan.Aim - ball, HeadingVector(runner.Heading));
		glm::vec2 want = (ball - aim * StandOff(runner) - runner.At) / left;
		const float most = TopSpeed(runner, true) + 0.8f;
		want *= Length(want) > most ? most / Length(want) : 1.0f;
		const glm::vec2 change = want - runner.Velocity;
		runner.Velocity += Unit(change, { 0.0f, 0.0f }) * std::min(Length(change), 40.0f * dt);
	}

	// How far from clean this one is met, 0.05 (all the time in the world) to 1 and more: a share of
	// what the foot has to get right. The dice only say to which side it goes.
	float MatchCore::Miss(const Runner& runner, const Kick& kick) const
	{
		if (Now != Phase::Play || kick.What == Do::Nothing)
		{
			return 0.10f;
		}

		const glm::vec2 facing = HeadingVector(runner.Heading);
		const glm::vec2 rel = Flat(Ball.Position) - runner.At;
		const bool head = runner.Doing == Action::Header;
		float miss = 0.10f;
		const float off = StandOff(runner);
		const bool turned = off < 0.3f; // The body is any way but forwards: only the distance counts.
		miss += turned ? 0.35f * std::max(0.0f, Length(rel) - std::abs(off) - 0.25f)
					   : 0.35f * std::max(0.0f, std::abs(glm::dot(rel, facing) - off - 0.02f) - 0.12f) + 0.25f * std::max(0.0f, std::abs(Cross(facing, rel)) - 0.2f);
		// Across the body, at a run.
		const float turn = Length(runner.Velocity) > 1.0f ? std::abs(WrapAngle(HeadingOf(kick.Aim - runner.At) - HeadingOf(runner.Velocity))) / Pi : 0.0f;
		miss += 0.45f * turn * Saturate(Length(runner.Velocity) / 8.0f);
		miss += kick.FirstTime ? 0.06f + 0.008f * glm::length(Ball.Velocity - Ground(runner.Velocity)) : 0.0f;
		miss += head ? 0.02f : 0.10f * Saturate((Ball.Position.y - Ball.Radius) / 0.8f) + 0.02f * std::abs(Ball.Velocity.y);
		miss += kick.Acrobatic || runner.Doing == Action::BicycleKick ? 0.10f : 0.0f;
		miss += 0.20f * Pressure(runner) + 0.45f * (1.0f - runner.Balance) + 0.5f * (1.0f - runner.Freshness) + 0.06f * World.Wet;
		miss *= runner.Chill > 0.0f || runner.Shock > 0.0f ? 2.0f : 1.0f;
		return miss * Tune(Slider::Chance, runner.Team);
	}

	void MatchCore::Strike(Runner& runner)
	{
		const Kick kick = runner.Plan;
		runner.Charge = runner.SuperHold = 0.0f;
		// Whatever it is hit with has to be at the ball. Nothing is struck from a yard away.
		const bool there = Owner == runner.Index || Owner < 0;
		const bool reached = Now != Phase::Play || (Owner == runner.Index && !AtFeet(runner)) || Meets(runner);

		if (!there || !reached)
		{
			return; // Fresh air.
		}

		if (runner.Doing == Action::ThrowIn)
		{
			Ball.Position = Ground(runner.At + HeadingVector(runner.Heading) * 0.35f, 2.05f);
		}

		if (kick.FirstTime && PassFrom >= 0 && PassFrom != runner.Index && TeamOf(PassFrom) == runner.Team)
		{
			Completed(runner);
		}

		Owner = -1;
		KickAge = 0.0f;
		LastTouch = runner.Index;
		LastTeam = runner.Team;
		runner.NoTouch = 0.38f;
		PassFrom = PassTo = -1;
		PassPerfect = false;
		OffsideMarks = 0;
		OffsideTeam = -1;
		DeadKind = Restart::None;

		if (kick.What == Do::Shoot || kick.What == Do::Finesse || kick.What == Do::ChipShot)
		{
			if (runner.Doing != Action::KeeperPunt)
			{
				StrikeShot(runner, kick);
				PathAge = 1.0f;
				return;
			}
		}

		StrikePass(runner, kick);
		PathAge = 1.0f;

		if (Drilling && runner.Kind == Role::Keeper && runner.Team == 1)
		{
			// Meant for the one who shoots, whatever shirt the keeper wears.
			PassFrom = -1;
			PassTo = PlayerIndex(0, 1);
			LastTeam = 0;
			LastTouch = PassTo;
			Sides[0].ReceiverLeft = 3.0f;
		}
	}

	void MatchCore::StrikePass(Runner& runner, const Kick& kick)
	{
		const glm::vec3 from = Ball.Position;
		const glm::vec2 start = Flat(from);
		const bool throwing = runner.Doing == Action::ThrowIn;
		const bool hand = runner.Doing == Action::KeeperThrow;
		const bool loft = kick.What == Do::Lob || kick.What == Do::Clear || kick.Lofted || throwing || runner.Doing == Action::KeeperPunt;
		const float skill = runner.Kind == Role::Keeper ? 62.0f : runner.Stats.Passing;
		const float speedUp = Tune(Slider::PassSpeed, runner.Team);
		glm::vec2 aim = kick.Aim;
		float arrive = kick.Pace > 0.0f ? kick.Pace : 8.2f + 3.6f * kick.Power;

		if (kick.Target >= 0 && !kick.Exact && kick.What != Do::Through && kick.What != Do::Clear)
		{
			// Where they will be, not where they are.
			const Runner& to = R(kick.Target);
			aim = to.At;

			for (int i = 0; i < 3; ++i)
			{
				const float d = Dist(start, aim);
				const float t = loft ? 0.75f + 0.036f * d : d / (0.5f * (SolveRoll(d, arrive, World) + arrive) * speedUp);
				aim = to.At + to.Velocity * std::min(t, 1.6f) * 0.85f;
			}

			const glm::vec2 most(Field.HalfLength - 0.5f, Field.HalfWidth - 0.5f);
			aim = glm::clamp(aim, -most, most);
		}

		const float miss = Miss(runner, kick);
		float wild = (0.010f + 0.00062f * (100.0f - skill)) * Tune(Slider::PassError, runner.Team) * (0.65f + 2.3f * miss);
		wild *= kick.Exact ? std::max(0.15f, 1.0f - 0.62f * Tune(Slider::AimHelp, runner.Team)) : 1.0f;
		const float d = std::max(Dist(start, aim), 0.6f);
		const float turn = Dice.Bell() * wild;
		glm::vec2 way = Unit(aim - start, HeadingVector(runner.Heading));
		way = { way.x * std::cos(turn) - way.y * std::sin(turn), way.x * std::sin(turn) + way.y * std::cos(turn) };
		const glm::vec2 landing = start + way * d * (1.0f + Dice.Bell() * wild * 1.2f);

		if (loft)
		{
			const float angle = throwing || hand ? (d > 8.0f ? 0.55f : 0.18f) : (runner.Doing == Action::KeeperPunt ? 0.80f : (kick.What == Do::Clear ? 0.62f : (kick.Exact ? Mix(0.66f, 0.38f, Saturate((d - 6.0f) / 16.0f)) : Mix(0.78f, 0.46f, Saturate((d - 6.0f) / 18.0f)))));
			// Backspin: it hangs and stops.
			const glm::vec3 spin = glm::cross(Ground(way), glm::vec3(0.0f, 1.0f, 0.0f)) * (throwing || hand ? 2.0f : 26.0f);
			Ball.Spin = spin;
			Ball.Velocity = SolveLob(from, landing, angle, World, spin);

			if (throwing)
			{
				const float most = 13.5f;
				const float speed = glm::length(Ball.Velocity);
				Ball.Velocity *= speed > most ? most / speed : 1.0f;
			}
		}
		else if (hand)
		{
			Ball.Spin = glm::vec3(0.0f);
			Ball.Velocity = SolveLob(from, start + way * std::max(1.5f, d * 0.55f), 0.05f, World);
			const float want = std::max(SolveRoll(d, arrive, World) * speedUp, 7.0f);
			const glm::vec2 flat = Unit(Flat(Ball.Velocity), way) * std::min(want, 18.0f);
			Ball.Velocity = Ground(flat, std::min(Ball.Velocity.y, 0.6f));
		}
		else
		{
			float speed = SolveRoll(d, kick.What == Do::Through && kick.Pace <= 0.0f ? std::max(4.2f, arrive - 4.0f) : arrive, World) * speedUp * (1.0f + 0.08f * Heat);
			speed = std::clamp(speed * (1.0f + Dice.Bell() * wild * 1.4f), 4.5f, 30.0f);
			// Not quite flat, not quite straight: it skips off a hurried foot and curls off its side.
			Ball.Velocity = Ground(way * speed, from.y > 0.5f ? 1.0f : std::max(0.0f, Dice.Bell()) * miss * 0.12f * speed);
			Ball.Spin = { 0.0f, turn * 160.0f, 0.0f };
		}

		if (kick.What == Do::Clear)
		{
			TellAt(MatchEventKind::Clearance, from, runner.Index);
			return;
		}

		// Through a gap, or first time when hot: the ones that charge the ball most.
		float nearest = 1.0e9f;
		int passed = 0;
		Each(1 - runner.Team,
			[&](const Runner& other)
			{
				const float share = NearestShare(start, landing, other.At);

				if (share > 0.08f && share < 0.95f)
				{
					nearest = std::min(nearest, Dist(start + (landing - start) * share, other.At));
				}

				const float side = Pitch::Side(runner.Team);
				passed += side * other.At.x > side * start.x && side * other.At.x < side * landing.x ? 1 : 0;
			});
		PassPerfect = d > 5.0f && ((passed > 0 && nearest < 2.6f) || (kick.FirstTime && d > 7.0f));
		PassFrom = runner.Index;
		PassTo = kick.Target;
		++Stats[static_cast<std::size_t>(runner.Team)].Passes;
		++Numbers[static_cast<std::size_t>(runner.Index)].Passes;
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];
		side.Receiver = kick.Target;
		side.ReceiverLeft = 3.0f;
		side.Holding = Setup.Controls[static_cast<std::size_t>(runner.Team)] == Control::Person && kick.Target >= 0;
		side.HeldStick = side.Before.Move;

		if (Setup.Rules.Offside && !throwing)
		{
			OffsideTeam = runner.Team;
			Each(runner.Team,
				[&](const Runner& mate)
				{
					if (mate.Index != runner.Index && OffsideAt(runner.Team, mate.At))
					{
						OffsideMarks |= 1u << mate.Index;
					}
				});
		}

		TellAt(loft && !throwing ? MatchEventKind::Lob : MatchEventKind::Pass, from, runner.Index, kick.Target, Saturate(glm::length(Ball.Velocity) / 24.0f));
	}

	void MatchCore::StrikeShot(Runner& runner, const Kick& kick)
	{
		const glm::vec3 from = Ball.Position;
		const float goal = Field.AttackX(runner.Team);
		const float distance = std::max(1.0f, Dist(Flat(from), { goal, std::clamp(kick.Aim.y, -Field.GoalHalfWidth, Field.GoalHalfWidth) }));
		const float boot = runner.Stats.Shooting;
		const bool head = runner.Doing == Action::Header;
		const bool curl = kick.What == Do::Finesse;
		const bool chip = kick.What == Do::ChipShot;
		const float charge = Saturate(kick.Power);
		float speed = Mix(16.5f, 30.0f, charge) * (0.86f + 0.0026f * boot) * Tune(Slider::ShotPower, runner.Team) * (1.0f + 0.16f * Heat);
		speed *= curl ? 0.80f : 1.0f;
		speed *= head ? 0.62f : (kick.FirstTime ? 1.06f : 1.0f);
		speed *= runner.HotFoot > 0.0f ? 1.18f : 1.0f;
		speed *= kick.Acrobatic ? 1.25f : 1.0f;
		// Where on the ball the foot lands: to the side of its middle, and under it.
		const float miss = Miss(runner, kick) * (1.45f - 0.0085f * boot) * (0.85f + 0.55f * charge * charge) * Tune(Slider::ShotError, runner.Team) * (curl ? 0.82f : 1.0f) * (kick.Exact ? std::max(0.3f, 1.0f - 0.38f * Tune(Slider::AimHelp, runner.Team)) : 1.0f);
		const float slice = Dice.Bell() * miss;
		const float under = Dice.Bell() * miss;
		speed *= 1.0f - std::min(0.45f, 0.55f * (slice * slice + under * under));
		// From a tight angle there is less to aim at.
		const float tight = 1.0f + 0.35f * std::max(0.0f, 1.0f - std::abs(goal - from.x) / std::max(distance, 0.1f));
		glm::vec3 target(goal, std::clamp(kick.Height, 0.15f, 6.0f), kick.Aim.y);
		target.z += slice * 0.13f * tight * distance;
		target.y = std::abs(target.y + (under * 0.095f + 0.006f * charge) * distance);
		glm::vec3 spin(0.0f);
		const glm::vec2 way = Unit(Flat(target - from));

		if (curl)
		{
			// Round whoever is in the way: outside in, towards the post it is meant for.
			const float side = kick.Aim.y > from.z ? 1.0f : -1.0f;
			spin.y = -side * Pitch::Side(runner.Team) * (34.0f + 0.4f * runner.Stats.Technique) * Tune(Slider::Curve, runner.Team);
		}
		else
		{
			spin = glm::cross(Ground(way), glm::vec3(0.0f, 1.0f, 0.0f)) * (chip ? 30.0f : 9.0f);
		}


		if (chip)
		{
			Ball.Velocity = SolveLob(from, { goal + Pitch::Side(runner.Team) * 0.8f, target.z }, std::clamp(0.62f + 0.12f * charge, 0.4f, 0.9f), World, spin);
		}
		else
		{
			Ball.Velocity = SolveShot(from, target, std::min(speed, 60.0f), World, spin);
		}

		// What the solver did not know about: a sliced one goes on bending.
		Ball.Spin = spin + glm::vec3(0.0f, -Pitch::Side(runner.Team) * slice * 55.0f, 0.0f);
		Burning = runner.HotFoot > 0.0f;
		runner.HotFoot = 0.0f;
		const bool real = distance < Field.HalfLength * 1.25f;
		Shooter = LastShot = runner.Index;
		ShotAge = 0.0f;
		ShotCounted = false;
		ShotNear = false;
		ShotChance = ShotOdds(runner, Flat(from), true) * (head ? 0.7f : 1.0f);

		if (real)
		{
			++Stats[static_cast<std::size_t>(runner.Team)].Shots;
			++Numbers[static_cast<std::size_t>(runner.Index)].Shots;
			Stats[static_cast<std::size_t>(runner.Team)].ExpectedGoals += ShotChance;
			AddHype(runner.Team, 0.03f + 0.03f * charge);
		}

		TellAt(MatchEventKind::Shot, from, runner.Index, -1, charge, static_cast<int>(runner.Doing));

		Each(1 - runner.Team,
			[&](Runner& other)
			{
				if (other.Kind == Role::Keeper)
				{
					other.Reacting = false; // A new one to read.
					other.Reaction = 0.0f;
				}
			});
	}

	void MatchCore::BeginSkill(Runner& runner, SkillMove move)
	{
		if (move == SkillMove::None || runner.Doing == Action::Skill)
		{
			return;
		}

		const SkillShape& shape = ShapeOf(static_cast<std::uint8_t>(move));
		runner.SkillRun = runner.LastSkill < 7.0f ? runner.SkillRun + 1 : 1;
		runner.LastSkill = 0.0f;
		runner.FooledBy = 0;
		runner.Charge = runner.SuperHold = 0.0f;
		runner.Way = HeadingVector(runner.Heading);
		runner.Pace = std::max(Length(runner.Velocity), 3.0f);
		runner.Stamina = std::max(0.0f, runner.Stamina - 0.04f * Tune(Slider::StaminaDrain, runner.Team));
		Begin(runner, Action::Skill, shape.Length, 0.5f, static_cast<int>(move));
		Tell(MatchEventKind::Skill, runner.Index, -1, shape.Hard, static_cast<int>(move));

		// Too hard for these feet?
		if (Dice.Chance(shape.Hard * (1.0f - runner.Stats.Technique * 0.01f) * 0.45f * Tune(Slider::TouchError, runner.Team)))
		{
			Loose(&runner);
			Ball.Velocity = Ground(runner.Way * 4.5f + RightOf(runner.Way) * Dice.Range(-2.5f, 2.5f), shape.Lift > 0.3f ? 3.0f : 0.0f);
		}
	}

	void MatchCore::StepSkill(Runner& runner, float dt)
	{
		const SkillShape& shape = ShapeOf(runner.Variant);
		const float share = Saturate(runner.Time / runner.Length);
		const float swing = std::sin(share * Pi);
		const float forward = shape.Forward < 0.0f ? shape.Forward * swing * 1.4f : Mix(std::min(runner.Pace, shape.Forward + 1.5f), shape.Forward, std::min(1.0f, share * 2.5f));
		const float quick = Mix(0.9f, 1.12f, runner.Stats.Agility * 0.01f) * std::sqrt(Tune(Slider::SprintSpeed, runner.Team));
		runner.Velocity = (runner.Way * forward + RightOf(runner.Way) * (runner.Lean * shape.Side * swing * 1.5f)) * quick;
		runner.At += runner.Velocity * dt;

		if (shape.Side > 0.0f && share > 0.45f && runner.Doing == Action::Skill)
		{
			// Out of it the way it went.
			runner.Heading = TurnToward(runner.Heading, HeadingOf(runner.Way * 1.5f + RightOf(runner.Way) * runner.Lean), 4.5f * dt);
		}
	}

	// Called while the leg is out: it wins the ball if it gets to it, and whatever else it meets, it meets.
	void MatchCore::TryTackle(Runner& runner)
	{
		const glm::vec2 ball = Flat(Ball.Position);
		const glm::vec2 foot = runner.At + runner.Way * 0.70f;
		const float reach = (0.34f + 0.0018f * runner.Stats.Defending) * Tune(Slider::TackleReach, runner.Team);
		const bool touches = Dist(ball, foot) < reach && Ball.Position.y < 1.0f + runner.Height;

		if (Owner < 0)
		{
			if (touches && glm::length(Ball.Velocity) < 17.0f)
			{
				runner.Struck = true;
				Ball.Velocity = Ground(runner.Velocity * 0.7f + runner.Way * 1.5f);
				Own(runner, true);
			}

			return;
		}

		Runner& man = R(Owner);

		if (man.Team == runner.Team || man.Doing == Action::KeeperHold)
		{
			return;
		}

		const bool shielded = Dist(runner.At + (ball - runner.At) * NearestShare(runner.At, ball, man.At), man.At) < 0.27f && Dist(man.At, runner.At) < Dist(ball, runner.At);
		int mine = 0;
		int theirs = 0;
		float deep = 0.0f;
		glm::vec3 out(0.0f);
		// The leg that is out, against whatever of the man it runs into.
		const bool body = DeepestPair(Shape(runner), Shape(man), mine, theirs, deep, out) && mine >= static_cast<int>(Part::LegL) && deep > 0.02f;

		if (!touches && !body)
		{
			return;
		}

		runner.Struck = true;

		if (Dice.Chance(Evasion(man)))
		{
			runner.Hesitation = 0.75f;

			if (man.Doing == Action::Skill && !(man.FooledBy & (1u << runner.Index)))
			{
				man.FooledBy |= 1u << runner.Index;
				++Stats[static_cast<std::size_t>(man.Team)].Skills;
				++Numbers[static_cast<std::size_t>(man.Index)].Skills;
				Tell(MatchEventKind::SkillBeat, man.Index, runner.Index, 0.6f, man.Variant);
				AddHype(man.Team, 0.09f / static_cast<float>(std::max(1, man.SkillRun)));
			}

			return;
		}

		// From behind there is a man in the way of the ball.
		const float behind = Saturate(glm::dot(HeadingVector(man.Heading), Unit(man.At - runner.At)));
		float odds = (shielded ? 0.30f : 0.80f) + 0.0055f * (runner.Stats.Defending - man.Stats.Technique) - 0.18f * behind + 0.15f * (1.0f - man.Balance);
		odds += man.Doing == Action::ChargeShot ? 0.10f : 0.0f;
		odds -= man.Tight ? 0.12f : 0.0f;
		odds *= Tune(Slider::TackleSuccess, runner.Team);

		if (touches && Dice.Chance(std::clamp(odds, 0.05f, 0.97f)))
		{
			++Stats[static_cast<std::size_t>(runner.Team)].Tackles;
			++Numbers[static_cast<std::size_t>(runner.Index)].Tackles;
			Tell(MatchEventKind::Tackle, runner.Index, man.Index);
			AddHype(runner.Team, 0.035f);
			Loose(&man);
			man.NoTouch = 0.45f;
			man.Hesitation = 0.3f;
			man.Balance -= 0.3f;

			// Clean when it is met in the middle of the foot.
			if (Dist(ball, foot) < reach * Dice.Range(0.45f, 1.05f))
			{
				Ball.Velocity = Ground(runner.Velocity * 0.6f + runner.Way * Dice.Range(0.6f, 2.2f));
				Own(runner, true);
			}
			else
			{
				const glm::vec2 way = Unit(runner.Way + Unit(ball - foot) * 0.8f);
				Ball.Velocity = Ground(way * Dice.Range(3.0f, 7.5f) + glm::vec2(Dice.Bell(), Dice.Bell()), Dice.Range(0.0f, 1.8f));
				LastTouch = runner.Index;
				LastTeam = runner.Team;
			}

			return;
		}

		Tell(MatchEventKind::TackleMissed, runner.Index, man.Index);
		runner.Hesitation = 0.45f;

		if (body && Dice.Chance((touches ? 0.20f : 0.42f) + 0.40f * behind))
		{
			man.Balance -= 0.45f;
			Knocked(man, Ground(runner.Way * 2.5f), static_cast<Part>(theirs));

			if (Dice.Chance(0.5f))
			{
				Begin(man, Action::Stumble, 0.5f, 0.5f);
			}

			// The faster the leg came, the worse.
			Foul(runner, man, 0.22f + 0.30f * behind + 0.0022f * runner.Stats.Aggression + 0.03f * std::max(0.0f, Length(runner.Velocity - man.Velocity) - 3.0f) + Dice.Range(-0.08f, 0.14f), false);
		}
	}

	void MatchCore::StepSlide(Runner& runner)
	{
		const float reach = 0.58f * Tune(Slider::TackleReach, runner.Team);
		const glm::vec2 foot = runner.At + runner.Way * 0.80f;
		const glm::vec2 ball = Flat(Ball.Position);
		const bool near = Dist(ball, foot) < reach && Ball.Position.y < 0.8f;

		if (near && Owner < 0 && glm::length(Ball.Velocity) < 26.0f && runner.NoTouch <= 0.0f)
		{
			runner.Struck = true;
			LastTouch = runner.Index;
			LastTeam = runner.Team;
			const bool shot = Shooter >= 0 && TeamOf(Shooter) != runner.Team;
			Ball.Velocity = Ground(runner.Way * 5.5f, 1.2f);
			Shooter = -1;
			PassFrom = -1;
			Tell(shot ? MatchEventKind::Block : MatchEventKind::Interception, runner.Index);
			return;
		}

		Each(1 - runner.Team,
			[&](Runner& man)
			{
				if (runner.Struck || man.Down() || man.Height > 0.6f || (man.FooledBy & (1u << runner.Index)))
				{
					return;
				}

				const bool has = Owner == man.Index && man.Doing != Action::KeeperHold;
				const float gap = Dist(man.At, foot);

				if (gap > 0.72f && !(has && near))
				{
					return;
				}

				if (Dice.Chance(Evasion(man)))
				{
					man.FooledBy |= 1u << runner.Index;
					runner.Hesitation = 0.8f;

					if (man.Doing == Action::Skill)
					{
						++Stats[static_cast<std::size_t>(man.Team)].Skills;
						++Numbers[static_cast<std::size_t>(man.Index)].Skills;
						Tell(MatchEventKind::SkillBeat, man.Index, runner.Index, 0.7f, man.Variant);
						AddHype(man.Team, 0.09f / static_cast<float>(std::max(1, man.SkillRun)));
					}

					return;
				}

				const float behind = Saturate(glm::dot(HeadingVector(man.Heading), runner.Way));

				if (!has && Dist(man.At, ball) > 1.4f && !Setup.Rules.Lawless && Setup.Controls[static_cast<std::size_t>(runner.Team)] != Control::Person)
				{
					// Hopped over: nobody meant that.
					man.FooledBy |= 1u << runner.Index;
					man.Balance -= 0.3f;
					return;
				}

				runner.Struck = true;

				if (has && near && Dice.Chance(std::clamp((0.72f + 0.005f * (runner.Stats.Defending - man.Stats.Technique) - 0.30f * behind) * Tune(Slider::TackleSuccess, runner.Team), 0.05f, 0.96f)))
				{
					++Stats[static_cast<std::size_t>(runner.Team)].Tackles;
					++Numbers[static_cast<std::size_t>(runner.Index)].Tackles;
					Tell(MatchEventKind::Tackle, runner.Index, man.Index, 1.0f);
					AddHype(runner.Team, 0.045f);
					Loose(&man);
					man.NoTouch = 0.6f;
					Ball.Velocity = Ground(runner.Way * Dice.Range(5.0f, 9.0f) + RightOf(runner.Way) * Dice.Range(-2.5f, 2.5f), Dice.Range(0.4f, 2.0f));
					LastTouch = runner.Index;
					LastTeam = runner.Team;

					if (Dice.Chance(0.45f))
					{
						Begin(man, Action::Stumble, 0.55f, 0.5f);
					}

					return;
				}

				Knocked(man, Ground(runner.Way * std::max(3.0f, Length(runner.Velocity))), man.RightFoot ? Part::ShinR : Part::ShinL);
				Floor(man, runner.Way, 0.35f, runner.Index);
				Foul(runner, man, 0.46f + 0.26f * behind + 0.0015f * runner.Stats.Aggression + Dice.Range(-0.1f, 0.18f), !has);
			});
	}

	void MatchCore::TryHit(Runner& runner)
	{
		Each(1 - runner.Team,
			[&](Runner& man)
			{
				if (runner.Struck || man.Down() || Dist(man.At, runner.At + runner.Way * 0.45f) > 0.88f || (man.FooledBy & (1u << runner.Index)))
				{
					return;
				}

				if (Dice.Chance(Evasion(man) * (man.Iron > 0.0f ? 0.0f : 1.0f)))
				{
					man.FooledBy |= 1u << runner.Index;
					runner.Hesitation = 0.9f;
					Tell(MatchEventKind::SkillBeat, man.Index, runner.Index, 0.8f, man.Variant);
					AddHype(man.Team, 0.08f);
					return;
				}

				runner.Struck = true;
				const bool has = Owner == man.Index;
				const float weight = std::clamp(0.62f + 0.0075f * (runner.Stats.Strength * Tune(Slider::Strength, runner.Team) - man.Stats.Strength * Tune(Slider::Strength, man.Team)), 0.25f, 1.0f);

				if (man.Iron > 0.0f)
				{
					// Like running into a lamp post.
					Floor(runner, -runner.Way, 0.5f, man.Index);
					TellAt(MatchEventKind::BigHit, Ground(runner.At, 1.0f), man.Index, runner.Index, 0.7f);
					return;
				}

				if (!Floor(man, runner.Way, weight, runner.Index))
				{
					return;
				}

				runner.Velocity *= 0.4f;
				++Stats[static_cast<std::size_t>(runner.Team)].BigHits;
				++Numbers[static_cast<std::size_t>(runner.Index)].BigHits;
				TellAt(MatchEventKind::BigHit, Ground(man.At, 1.0f), runner.Index, man.Index, weight, has ? 1 : 0);
				AddHype(runner.Team, has ? 0.06f : 0.02f);

				if (!has)
				{
					EarnPower(man.Team, 0.45f); // What is taken out on the innocent is paid for.
				}

				Foul(runner, man, 0.5f + 0.25f * weight + Dice.Range(-0.1f, 0.15f), !has);
			});
	}

	bool MatchCore::Floor(Runner& victim, const glm::vec2& push, float force, int by, bool hazard)
	{
		if (victim.Iron > 0.0f || victim.Ghost > 0.0f || victim.Flying > 0.0f || victim.Safe > 0.0f || victim.Doing == Action::SuperCharge || !victim.Playing())
		{
			return false;
		}

		(void)by;
		(void)hazard;

		if (Owner == victim.Index)
		{
			Loose(&victim);
			Ball.Velocity = Ground(push * Dice.Range(2.0f, 5.0f) + glm::vec2(Dice.Range(-2.0f, 2.0f), Dice.Range(-2.0f, 2.0f)), Dice.Range(1.0f, 3.0f));
		}

		const float fly = force * Tune(Slider::HitForce);

		if (victim.BlowAge > 0.05f)
		{
			Knocked(victim, Ground(push * (3.0f + 6.0f * fly), 1.0f), Part::Trunk);
		}

		victim.Velocity = push * (2.6f + 6.5f * fly);
		victim.Rise = 1.2f + 3.2f * std::min(fly, 3.0f);
		victim.Height = std::max(victim.Height, 0.02f);
		victim.Way = push;
		victim.Charge = victim.SuperHold = 0.0f;
		victim.Lean = Cross(HeadingVector(victim.Heading), push) > 0.0f ? 1.0f : -1.0f;
		const float length = (0.62f + 0.65f * force) * Tune(Slider::DownTime);
		// Variant: thrown forwards (1) or backwards (0).
		Begin(victim, Action::KnockDown, length, 0.5f, glm::dot(HeadingVector(victim.Heading), push) > 0.0f ? 1 : 0);
		victim.Safe = length + 1.3f;
		return true;
	}

	void MatchCore::HeatBall(float amount)
	{
		Heat = Saturate(Heat + amount * Tune(Slider::HeatGain));
		HeatRest = 2.6f;
	}

	void MatchCore::Touched(const Runner& runner)
	{
		if (Shooter >= 0 && Shooter != runner.Index)
		{
			SuperShot = false;
			Burning = false;
		}

		LastTouch = runner.Index;
		LastTeam = runner.Team;
	}

	void MatchCore::Loose(Runner* by)
	{
		if (by && Owner == by->Index)
		{
			by->Charge = by->SuperHold = 0.0f;
			by->NoTouch = std::max(by->NoTouch, 0.3f);

			if (by->Doing == Action::ChargeShot || by->Doing == Action::KeeperHold)
			{
				by->Doing = Action::Move;
			}
		}

		Owner = -1;
		PathAge = 1.0f;
	}

	// A pass has arrived, to be held or to be played on at once.
	void MatchCore::Completed(const Runner& runner)
	{
		++Stats[static_cast<std::size_t>(runner.Team)].PassesDone;
		++Numbers[static_cast<std::size_t>(PassFrom)].PassesDone;
		HeatBall(PassPerfect ? 0.26f : 0.12f);
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];
		++side.PassRun;
		AddHype(runner.Team, PassPerfect ? 0.03f : 0.008f);

		if (PassPerfect)
		{
			Tell(MatchEventKind::PerfectPass, PassFrom, runner.Index, Heat);
		}

		AssistFrom = PassFrom;
		AssistTo = runner.Index;
		AssistAge = 0.0f;
	}

	void MatchCore::Own(Runner& runner, bool won)
	{
		const int before = LastTeam;

		if (OffsideTeam == runner.Team && (OffsideMarks & (1u << runner.Index)))
		{
			++Stats[static_cast<std::size_t>(runner.Team)].Offsides;
			TellAt(MatchEventKind::Offside, Ground(runner.At), runner.Index);
			Tell(MatchEventKind::Whistle, -1, -1, 0.0f);
			const glm::vec2 most(Field.HalfLength - 0.8f, Field.HalfWidth - 0.8f);
			StopPlay(Restart::FreeKick, 1 - runner.Team, glm::clamp(runner.At, -most, most));
			return;
		}

		OffsideMarks = 0;
		OffsideTeam = -1;

		if (PassFrom >= 0 && PassFrom != runner.Index)
		{
			if (TeamOf(PassFrom) == runner.Team)
			{
				Completed(runner);
			}
			else if (!won)
			{
				Tell(MatchEventKind::Interception, runner.Index, PassFrom);
			}
		}

		if (before != runner.Team)
		{
			Heat *= 0.35f;
			Sides[static_cast<std::size_t>(before)].PassRun = 0;
			Sides[static_cast<std::size_t>(runner.Team)].NextPlan = 0.0f;
			Sides[static_cast<std::size_t>(before)].NextPlan = 0.0f;
		}

		PassFrom = PassTo = -1;
		Shooter = -1;
		SuperShot = Burning = false;
		Owner = runner.Index;
		Touched(runner);
		runner.TouchPhase = 0.0f;
		runner.NextThought = std::max(0.16f + 0.55f * Delay(runner.Team), 0.0f);
		runner.Intent = {};
		runner.WantsSuper = false;
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];
		side.Receiver = -1;

		if (Setup.Controls[static_cast<std::size_t>(runner.Team)] == Control::Person && runner.Kind != Role::Keeper)
		{
			side.Controlled = runner.Index;
		}
	}

} // namespace SuperStrikers
