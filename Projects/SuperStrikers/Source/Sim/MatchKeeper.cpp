#include "Sim/MatchCore.h"

// The one with the gloves. A save is not a dice roll on its own: the keeper sees the shot after a
// moment, guesses where it will be, throws the body there, and the hands meet the ball or do not.
namespace SuperStrikers
{

	namespace
	{

		float Nimble(const Runner& keeper, float tune) { return std::clamp((0.42f + 0.0084f * keeper.Stats.Reflexes) * tune, 0.0f, 1.9f); }

	} // namespace

	bool MatchCore::MayHandle(const Runner& keeper, const glm::vec3& ball) const
	{
		return std::abs(ball.x + Pitch::Side(keeper.Team) * Field.HalfLength) < Field.BoxLength + Ball.Radius && std::abs(ball.z) < Field.BoxHalfWidth + Ball.Radius;
	}

	bool MatchCore::GoesUp(int team) const
	{
		const float roam = Tune(Slider::KeeperRoam, team);

		if (Setup.Rules.Nerve == KeeperNerve::StaysHome || roam <= 0.01f)
		{
			return false;
		}

		if (Setup.Rules.Nerve == KeeperNerve::Reckless)
		{
			return true;
		}

		const bool last = Half == 2 || !Setup.Rules.Halves;
		const float left = HalfSeconds() - HalfClock;
		const float all = HalfSeconds() * (Setup.Rules.Halves ? 2.0f : 1.0f);
		const int behind = Score[static_cast<std::size_t>(1 - team)] - Score[static_cast<std::size_t>(team)];

		if (!last || Half == 3)
		{
			return false;
		}

		if (Setup.Rules.Nerve == KeeperNerve::Bold)
		{
			return behind >= 0 && behind <= 3 && left < all * 0.10f * roam;
		}

		return behind >= 1 && behind <= 2 && left < all * 0.055f * roam;
	}

	Order MatchCore::ThinkKeeper(Runner& keeper, float dt)
	{
		const int team = keeper.Team;
		const float side = Pitch::Side(team);
		const glm::vec2 goal(-side * Field.HalfLength, 0.0f);
		const float mind = Skillful(team);
		const float skill = Nimble(keeper, Tune(Slider::KeeperSkill, team));
		const float roam = Tune(Slider::KeeperRoam, team);
		const glm::vec2 ball = Flat(Ball.Position);
		Order order;

		if (!keeper.Free() && keeper.Doing != Action::KeeperHold)
		{
			return order;
		}

		if (Owner == keeper.Index)
		{
			const bool hands = keeper.Doing == Action::KeeperHold;

			if (hands)
			{
				// With the ball in the arms the box is the end of the world.
				keeper.At.x = side * std::min(side * keeper.At.x, -Field.HalfLength + Field.BoxLength - 0.5f);
				keeper.At.y = std::clamp(keeper.At.y, -Field.BoxHalfWidth + 0.5f, Field.BoxHalfWidth - 0.5f);
			}


			if (keeper.HoldTime > (Setup.Fast || Drilling ? 0.7f : 1.1f) + 1.2f * (1.0f - mind) || !hands)
			{
				Release(keeper);
			}
			else if (hands)
			{
				order.Move = Unit(glm::vec2(goal.x + side * std::min(3.5f, Field.BoxLength * 0.6f), keeper.At.y * 0.7f) - keeper.At) * 0.35f;
			}

			return order;
		}

		// A shot on its way.
		if (Shooter >= 0 && TeamOf(Shooter) != team && Owner < 0 && side * Ball.Velocity.x < -3.0f)
		{
			ReadShot(keeper);

			if (keeper.Reacting)
			{
				keeper.Reaction -= dt;

				if (keeper.Reaction > 0.0f)
				{
					return order;
				}

				// Seen: how long until it is here?
				const float vx = std::max(1.0f, std::abs(Ball.Velocity.x));
				const float left = std::max(0.0f, side * (Ball.Position.x - keeper.SavePoint.x) / vx);
				const glm::vec2 to = Flat(keeper.SavePoint) - keeper.At;
				const float d = Length(to);
				const float high = keeper.SavePoint.y;

				if (!MayHandle(keeper, keeper.SavePoint))
				{
					// Out here it is the body or nothing.
					if (d < 1.6f && high < 0.7f && left < 0.25f && d > 0.4f)
					{
						keeper.Way = Unit(to, { 0.0f, 1.0f });
						keeper.Pace = 5.2f;
						Begin(keeper, Action::StandTackle, 0.44f, 0.38f);
					}

					order.Move = Unit(to) * std::min(1.0f, d);
					order.Sprint = true;
					return order;
				}

				const float stretch = (0.62f + 0.0042f * keeper.Stats.Reach) * Tune(Slider::KeeperReach, team);

				if (d < 0.55f && high < 2.2f + 0.2f * stretch)
				{
					if (left < 0.22f)
					{
						keeper.Way = Unit(to, { 0.0f, 1.0f });
						keeper.Pace = d / 0.2f;
						keeper.Lean = 0.0f;
						Begin(keeper, Action::KeeperCatch, 0.55f, 0.35f, high < 0.6f ? 0 : (high < 1.5f ? 1 : 2));
					}

					return order;
				}

				const float dive = std::clamp(d - stretch * 0.75f, 0.1f, 4.0f);
				const float fly = 0.16f + dive / 6.6f;

				if (left < fly + 0.06f || left < 0.3f)
				{
					// Now. As far as the legs throw it, and not a hand farther.
					const float time = std::max(left, 0.14f);
					keeper.Way = Unit(to, { 0.0f, 1.0f });
					keeper.Pace = std::min(dive / time, (5.2f + 0.030f * keeper.Stats.Agility) * std::sqrt(std::max(0.1f, Tune(Slider::KeeperReach, team))) * Mix(0.8f, 1.1f, std::min(1.0f, skill)));
					keeper.Lean = side * keeper.Way.y > 0.0f ? 1.0f : -1.0f;
					keeper.Rise = std::clamp((high - 0.7f) * 2.4f, 0.0f, 4.0f);
					Begin(keeper, Action::KeeperDive, 0.85f, std::clamp(time / 0.85f, 0.15f, 0.6f), high < 0.65f ? 0 : (high < 1.4f ? 1 : 2));
					return order;
				}

				order.Move = Unit(to) * std::min(1.0f, d);
				order.Sprint = d > 1.0f;
				return order;
			}
		}
		else
		{
			keeper.Reacting = false;
		}

		const float out = std::abs(ball.x - goal.x);
		const bool mine = std::abs(ball.x - goal.x) < Field.BoxLength + 1.5f * roam && std::abs(ball.y) < Field.BoxHalfWidth + 1.0f;

		keeper.Truce = std::max(0.0f, keeper.Truce - dt);
		const bool leaves = keeper.Truce > 0.0f;

		// A loose ball nobody else gets to first.
		if (Owner < 0 && !leaves && (mine || (roam > 1.2f && out < Field.BoxLength * 2.0f)))
		{
			glm::vec2 where(0.0f);
			const float t = MeetTime(keeper, &where);
			float theirs = 1.0e9f;
			Each(1 - team, [&](const Runner& other) { theirs = std::min(theirs, MeetTime(other)); });
			float friends = 1.0e9f;
			Each(team, [&](const Runner& mate) { friends = mate.Index != keeper.Index ? std::min(friends, MeetTime(mate)) : friends; });

			if (t < theirs + 0.05f && (t < friends + 0.25f || t < 0.5f) && std::abs(where.x - goal.x) < Field.BoxLength * (0.9f + 0.4f * roam))
			{
				order.Move = Unit(where - keeper.At) * std::min(1.0f, Dist(where, keeper.At) * 2.0f);
				order.Sprint = true;
				return order;
			}
		}

		// Alone against one: out, make the goal small, and at the feet.
		if (Owner >= 0 && TeamOf(Owner) != team && !leaves)
		{
			const Runner& man = R(Owner);
			const float d = Dist(man.At, goal);
			float help = 1.0e9f;
			Each(team, [&](const Runner& mate) { help = mate.Index != keeper.Index && !mate.Down() && Dist(mate.At, goal) < d + 0.5f ? std::min(help, Dist(mate.At, man.At)) : help; });
			// In training everybody is alone: it stays home until one is really through.
			const bool alone = help > 2.4f && d < Field.BoxLength * (Drilling ? 0.75f : 1.6f) + 2.0f * (roam - 1.0f);

			if (alone && !keeper.Rushing && Dice.Chance((0.5f + 1.6f * mind) * roam * dt))
			{
				keeper.Rushing = true;
			}

			keeper.Rushing = keeper.Rushing && d < Field.BoxLength * 2.0f;

			if (Dist(ball, keeper.At) < 1.75f && man.Doing != Action::ShortPass && Dice.Chance((1.8f + 3.5f * mind) * dt))
			{
				keeper.Way = Unit(ball - keeper.At);
				keeper.Pace = 5.2f;
				keeper.Heading = HeadingOf(keeper.Way);

				if (!MayHandle(keeper, Ground(keeper.At + keeper.Way * 1.2f)) || !MayHandle(keeper, Ball.Position))
				{
					// Too far out for the hands: a tackle like anybody's.
					Begin(keeper, Action::StandTackle, 0.44f, 0.38f);
					return order;
				}

				Begin(keeper, Action::KeeperSmother, 0.7f, 0.3f);
				return order;
			}

			if (keeper.Rushing)
			{
				const glm::vec2 to = ball + Unit(goal - ball) * 0.8f - keeper.At;
				order.Move = Unit(to) * std::min(1.0f, Length(to));
				order.Sprint = Length(to) > 2.0f;
				return order;
			}
		}
		else if (keeper.Rushing && Setup.Controls[static_cast<std::size_t>(team)] != Control::Person)
		{
			keeper.Rushing = false;
		}

		// Between the ball and the middle of the goal, farther out the farther off the ball is.
		const glm::vec2 from = Unit(ball - goal, { side, 0.0f });
		const float d = Dist(ball, goal);
		float off = Mix(0.55f, 2.1f, SmoothStep(4.0f, 14.0f, d)) + 1.6f * SmoothStep(Field.HalfLength * 0.9f, Field.HalfLength * 1.8f, d);
		off = std::clamp(off * Mix(0.6f, 1.0f, std::min(roam, 1.0f)) + std::max(0.0f, roam - 1.0f) * SmoothStep(10.0f, 30.0f, d) * 4.0f, 0.4f, d * 0.6f + 0.4f);
		glm::vec2 stand = goal + from * off;
		stand.y = std::clamp(stand.y, -Field.GoalHalfWidth * 0.92f, Field.GoalHalfWidth * 0.92f);
		stand.x = side * std::max(side * stand.x, -Field.HalfLength + 0.35f);
		const glm::vec2 way = stand - keeper.At;
		const float l = Length(way);
		order.Move = l > 0.08f ? Unit(way) * std::min(1.0f, l * 1.3f) : glm::vec2(0.0f);
		order.Sprint = l > 4.0f;
		order.Close = true;
		return order;
	}

	void MatchCore::ReadShot(Runner& keeper)
	{
		if (keeper.Reacting)
		{
			return;
		}

		const float side = Pitch::Side(keeper.Team);
		// Where the ball goes through the keeper's own line across the goal.
		const float plane = side * std::min(side * keeper.At.x + 0.25f, side * Ball.Position.x);
		glm::vec3 there(0.0f);
		bool found = false;

		for (int i = 1; i < Path.Count; ++i)
		{
			const glm::vec3& a = Path.Points[static_cast<std::size_t>(i - 1)];
			const glm::vec3& b = Path.Points[static_cast<std::size_t>(i)];

			if (side * a.x >= side * plane && side * b.x < side * plane)
			{
				const float t = (a.x - plane) / std::max(1.0e-4f, a.x - b.x == 0.0f ? 1.0e-4f : std::abs(a.x - b.x));
				there = glm::mix(a, b, Saturate(std::abs(t)));
				found = true;
				break;
			}
		}

		if (!found || std::abs(there.z) > Field.GoalHalfWidth + 0.7f || there.y > Field.GoalHeight + 0.6f)
		{
			return; // Not one to dive for.
		}

		const float skill = Nimble(keeper, Tune(Slider::KeeperSkill, keeper.Team));
		const float mind = Skillful(keeper.Team);
		float wait = Mix(0.33f, 0.12f, std::min(1.2f, skill * 0.72f + 0.28f * mind));
		// Through a crowd it is seen late.
		int crowd = 0;
		Everyone(
			[&](const Runner& other)
			{
				if (other.Index != keeper.Index && other.Index != Shooter)
				{
					const glm::vec2 from = Flat(Ball.Position);
					const float share = NearestShare(from, keeper.At, other.At);
					crowd += share > 0.05f && share < 0.95f && Dist(other.At, from + (keeper.At - from) * share) < 0.6f ? 1 : 0;
				}
			});
		wait += 0.045f * static_cast<float>(std::min(crowd, 3));
		const float speed = glm::length(Ball.Velocity);
		float guess = (0.07f + 0.009f * std::max(0.0f, speed - 14.0f)) * std::max(0.12f, 1.55f - skill);
		guess *= 1.0f + 0.5f * Heat + (Burning ? 0.7f : 0.0f) + 0.3f * World.Wet;

		// Long into sudden death the legs go, the keepers' first.
		if (Half == 3)
		{
			const float tired = SmoothStep(60.0f, 240.0f, SuddenTime);
			wait += 0.35f * tired;
			guess += 0.8f * tired;
		}

		keeper.Reacting = true;
		keeper.Reaction = wait * Dice.Range(0.85f, 1.2f);
		keeper.SavePoint = there + glm::vec3(0.0f, Dice.Bell() * guess * 0.6f, Dice.Bell() * guess);
		keeper.SavePoint.y = std::max(0.1f, keeper.SavePoint.y);
	}

	void MatchCore::StepDive(Runner& keeper)
	{
		const float share = keeper.Time / keeper.Length;
		const bool dive = keeper.Doing == Action::KeeperDive;
		const bool smother = keeper.Doing == Action::KeeperSmother;
		const float fade = dive ? std::max(0.0f, 1.0f - std::max(0.0f, share - keeper.Contact) * 3.2f) : std::max(0.0f, 1.0f - share * (smother ? 1.3f : 2.2f));
		keeper.Velocity = keeper.Way * keeper.Pace * fade;

		if (Owner == keeper.Index || keeper.NoTouch > 0.0f || Now != Phase::Play)
		{
			return;
		}

		const float reach = Tune(Slider::KeeperReach, keeper.Team);

		if (smother)
		{
			if (Owner >= 0 && TeamOf(Owner) != keeper.Team && !keeper.Struck && Dist(Flat(Ball.Position), keeper.At + keeper.Way * 0.4f) < 0.95f * reach)
			{
				keeper.Struck = true;
				Runner& man = R(Owner);

				if (Dice.Chance(Evasion(man) * 0.8f))
				{
					man.FooledBy |= 1u << keeper.Index;
					Tell(MatchEventKind::SkillBeat, man.Index, keeper.Index, 0.9f, man.Variant);
					AddHype(man.Team, 0.12f);
					return;
				}

				const float odds = (0.52f + 0.003f * keeper.Stats.Handling - 0.0025f * (man.Stats.Technique - 50.0f)) * std::min(1.4f, std::max(0.2f, Tune(Slider::KeeperSkill, keeper.Team)));

				if (Dice.Chance(odds))
				{
					Loose(&man);
					man.NoTouch = 0.8f;
					Own(keeper, true);
					Tell(MatchEventKind::Save, keeper.Index, man.Index, 0.6f);
					++Stats[static_cast<std::size_t>(keeper.Team)].Saves;
					++Numbers[static_cast<std::size_t>(keeper.Index)].Saves;
				}
				else if (Dice.Chance(0.25f))
				{
					Floor(man, keeper.Way, 0.2f, keeper.Index);
					Foul(keeper, man, 0.5f + Dice.Range(-0.15f, 0.2f), false);
				}
			}
			else if (Owner < 0)
			{
				TrySave(keeper, Ground(keeper.At + keeper.Way * 0.4f, 0.3f), 0.75f * reach);
			}

			return;
		}

		if (Owner >= 0)
		{
			return;
		}

		const float stretch = (0.62f + 0.0042f * keeper.Stats.Reach) * reach;

		if (dive)
		{
			// Hands out in front of the body, a little ahead and above it.
			const float far = std::min(1.0f, share / std::max(0.05f, keeper.Contact));
			const float y = keeper.Height + (keeper.Variant == 0 ? 0.28f : (keeper.Variant == 1 ? 0.85f : 1.45f));
			TrySave(keeper, Ground(keeper.At + keeper.Way * stretch * 0.75f * far, y), 0.52f + 0.30f * stretch);
			return;
		}

		TrySave(keeper, Ground(keeper.At, keeper.Variant == 0 ? 0.4f : (keeper.Variant == 1 ? 1.05f : 1.85f)), 0.85f);
	}

	bool MatchCore::TrySave(Runner& keeper, const glm::vec3& hands, float reach)
	{
		if (keeper.NoTouch > 0.0f || !MayHandle(keeper, Ball.Position))
		{
			return false;
		}

		// The ball moves half a metre a tick when it is really struck: along the way it takes now.
		const glm::vec3 step = Ball.Velocity * TickSeconds * Tune(Slider::GameSpeed);
		const float l2 = std::max(1.0e-6f, glm::dot(step, step));
		const float share = Saturate(glm::dot(hands - Ball.Position, step) / l2);
		// Tall bodies: up and down counts for less.
		glm::vec3 gap = Ball.Position + step * share - hands;
		gap.y *= 0.62f;
		const float off = glm::length(gap);

		if (off > reach + Ball.Radius - BallRadius)
		{
			return false;
		}

		const bool shot = Shooter >= 0 && TeamOf(Shooter) != keeper.Team;
		const float speed = glm::length(Ball.Velocity);
		const float skill = Nimble(keeper, Tune(Slider::KeeperSkill, keeper.Team));

		if (!shot || speed < 8.0f)
		{
			// Picks it up.
			if (shot && !ShotCounted)
			{
				ShotCounted = true;
				++Stats[static_cast<std::size_t>(TeamOf(Shooter))].OnTarget;
				++Stats[static_cast<std::size_t>(keeper.Team)].Saves;
				++Numbers[static_cast<std::size_t>(keeper.Index)].Saves;
				Tell(MatchEventKind::Save, keeper.Index, Shooter, 0.1f);
			}

			Own(keeper, false);

			if (Owner != keeper.Index)
			{
				return true;
			}

			if (keeper.Free() || keeper.Doing == Action::GetUp)
			{
				keeper.HoldTime = 0.0f;
				Begin(keeper, Action::KeeperHold, 10.0f, 0.5f);
			}

			return true;
		}

		if (!ShotCounted)
		{
			ShotCounted = true;
			++Stats[static_cast<std::size_t>(TeamOf(Shooter))].OnTarget;
		}

		const float edge = Saturate(off / std::max(reach, 0.1f)); // Fingertips or the middle of the gloves.
		float odds = 0.97f - 0.55f * std::pow(edge, 2.5f) - (keeper.Doing == Action::KeeperDive ? 0.021f : 0.014f) * std::max(0.0f, speed - 16.0f);
		odds *= Mix(0.74f, 1.10f, std::min(1.0f, skill));
		odds -= 0.16f * Heat + (Burning ? 0.30f : 0.0f);

		// Straight at the body, high or low, the whole keeper is behind it: only a real hammer gets through.
		const glm::vec2 line = Flat(Ball.Velocity);
		const float wide = Length(line) > 1.0f ? std::abs(Cross(Unit(line), keeper.At - Flat(Ball.Position))) : off;
		const bool square = keeper.Doing != Action::KeeperDive && wide < 0.55f && Ball.Position.y < 2.35f + keeper.Height;

		if (square)
		{
			odds = std::max(odds, (0.985f - 0.006f * std::max(0.0f, speed - 22.0f)) * Mix(0.90f, 1.0f, std::min(1.0f, skill)) - 0.05f * Heat - (Burning ? 0.25f : 0.0f));
		}

		if (SuperShot)
		{
			// Got to it: the better it was struck, the harder it is to keep out, but nobody is helpless.
			// Right behind it a keeper stands a far better chance than with the fingertips.
			odds = (Mix(0.96f, 0.46f, SuperQuality) - 0.16f * edge + (square ? 0.14f : 0.0f)) * Mix(0.70f, 1.12f, std::min(1.0f, skill)) / std::max(0.4f, std::sqrt(Tune(Slider::SuperPower, TeamOf(Shooter))));
			odds = std::min(odds, 0.93f);
		}

		const float hard = Saturate(0.25f + 0.5f * edge + 0.02f * (speed - 14.0f));

		if (!Dice.Chance(std::clamp(odds, 0.0f, 0.985f)))
		{
			// A hand on it, no more.
			keeper.NoTouch = 1.0f;

			if (SuperShot || Burning)
			{
				Floor(keeper, Unit(Flat(Ball.Velocity)), 0.8f, Shooter, true);
			}
			else
			{
				Ball.Velocity *= 0.86f;
				Ball.Velocity.y += Dice.Range(-0.5f, 0.8f);
				PathAge = 1.0f;
			}

			return true;
		}

		const int shooter = Shooter;
		++Stats[static_cast<std::size_t>(keeper.Team)].Saves;
		++Numbers[static_cast<std::size_t>(keeper.Index)].Saves;
		Tell(MatchEventKind::Save, keeper.Index, shooter, hard);
		AddHype(keeper.Team, 0.05f + 0.08f * hard);
		EarnPower(TeamOf(shooter), 0.30f);
		const bool super = SuperShot;
		const float hold = (0.30f + 0.0065f * keeper.Stats.Handling) * (1.0f - (square ? 0.35f : 0.75f) * edge) - 0.018f * std::max(0.0f, speed - 17.0f) - 0.2f * World.Wet - (SuperShot ? 1.0f : 0.0f);

		if (Dice.Chance(hold))
		{
			Own(keeper, false);

			if (Owner == keeper.Index && (keeper.Free() || keeper.Doing == Action::GetUp))
			{
				keeper.HoldTime = 0.0f;
				Begin(keeper, Action::KeeperHold, 10.0f, 0.5f);
			}

			return true;
		}

		// Away: wide of the goal if the hands are any good, back where it came from if not.
		Tell(MatchEventKind::Parry, keeper.Index, shooter, hard);
		const float side = Pitch::Side(keeper.Team);
		const float across = Ball.Position.z - keeper.At.y >= 0.0f ? 1.0f : -1.0f;
		const float clean = Dice.Unit() * (0.4f + 0.007f * keeper.Stats.Handling);
		glm::vec2 out = Unit({ side * (Field.Walls ? Dice.Range(0.35f, 1.0f) : Dice.Range(-0.7f, 0.7f)), across * Mix(0.1f, 1.6f, clean) });
		const float hit = std::clamp(speed * Dice.Range(0.25f, 0.42f), 4.0f, 11.0f);
		Ball.Velocity = Ground(out * hit, Dice.Range(0.5f, 4.5f));
		Ball.Spin *= -0.2f;
		Shooter = -1;
		SuperShot = Burning = false;
		PassFrom = PassTo = -1;
		LastTouch = keeper.Index;
		LastTeam = keeper.Team;
		keeper.NoTouch = 0.45f;
		keeper.Reacting = false;
		PathAge = 1.0f;

		if (super)
		{
			// Beaten away with everything there is, and thrown back by it.
			Ball.Velocity *= 1.35f;
			Floor(keeper, Unit(Flat(-Ball.Velocity), { -side, 0.0f }), 0.45f, shooter, true);
		}

		return true;
	}

	void MatchCore::Release(Runner& keeper)
	{
		const int team = keeper.Team;
		const float mind = Skillful(team);
		Order order;

		if (Drilling)
		{
			// Training: rolled or thrown straight back to whoever hit it.
			const Runner& shooter = R(PlayerIndex(1 - team, 1));
			order.What = Dist(shooter.At, keeper.At) > 13.0f ? Do::Lob : Do::Pass;
			order.Aim = shooter.At + shooter.Velocity * 0.3f + Unit(keeper.At - shooter.At) * 0.5f;

			// To somebody at its feet: rolled out to the edge of the box, to run onto.
			const glm::vec2 goal(Pitch::Side(1 - team) * Field.HalfLength, 0.0f);

			if (Dist(shooter.At, goal) < 9.0f || Dist(shooter.At, keeper.At) < 5.0f)
			{
				order.What = Do::Pass;
				order.Aim = goal + Unit(glm::vec2(-goal.x, (shooter.At.y - goal.y) * 1.5f)) * 11.0f;
				order.Power = 0.08f;
			}

			keeper.Truce = 2.6f;
			keeper.Rushing = false;
			order.Power = 0.25f;
			PlanKick(keeper, order, false);
			return;
		}

		float worth = keeper.HoldTime > 3.2f ? 0.0f : 0.012f;
		Each(team,
			[&](const Runner& mate)
			{
				if (mate.Index == keeper.Index || mate.Down())
				{
					return;
				}

				const float d = Dist(mate.At, keeper.At);
				const float open = Saturate(SpaceAt(team, mate.At) / 4.0f);

				if (d < 22.0f && d > 3.0f)
				{
					const float odds = PassOdds(keeper, mate.At, mate.Index, 13.0f, false);
					const float value = (odds * odds * (0.03f + Threat(team, mate.At)) * (0.5f + 0.7f * open) - (1.0f - odds) * 0.10f) * Dice.Range(Mix(0.6f, 0.95f, mind), 1.15f);

					if (value > worth)
					{
						worth = value;
						order.What = Do::Pass;
						order.Target = mate.Index;
						order.Aim = mate.At;
						order.Power = 0.4f;
					}
				}

				if (d > 9.0f)
				{
					const float odds = PassOdds(keeper, mate.At, mate.Index, 14.0f, true) * 0.8f;
					const float value = (odds * (0.02f + Threat(team, mate.At)) * (0.5f + 0.6f * open) - (1.0f - odds) * 0.015f) * Dice.Range(Mix(0.6f, 0.95f, mind), 1.15f);

					if (value > worth)
					{
						worth = value;
						order.What = Do::Lob;
						order.Target = mate.Index;
						order.Aim = mate.At;
						order.Power = 0.6f;
					}
				}
			});

		if (order.What == Do::Nothing)
		{
			if (keeper.Doing == Action::KeeperHold && keeper.HoldTime < 3.4f)
			{
				return; // Waits for something better.
			}

			order.What = Do::Clear;
			order.Aim = { Pitch::Side(team) * Field.HalfLength * Dice.Range(0.1f, 0.45f), Dice.Range(-0.6f, 0.6f) * Field.HalfWidth };
			order.Power = 0.8f;
		}

		PlanKick(keeper, order, false);
	}

} // namespace SuperStrikers
