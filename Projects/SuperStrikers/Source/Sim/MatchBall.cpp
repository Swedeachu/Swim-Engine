#include "Sim/MatchCore.h"
#include "Sim/SkillShapes.h"

// Feet, bodies and a ball that belongs to nobody. A player "has" the ball only by reaching it
// first, again and again: between two touches it rolls as any other ball does, and whoever gets a
// foot to it, or stands in its way, changes where it goes.
namespace SuperStrikers
{

	namespace
	{

		constexpr float BodyRadius = 0.36f;	  // Of one player to another,
		constexpr float FootReach = 0.82f;	  // From the middle of a player to a ball they can touch.
		constexpr float HeadHeight = 2.05f;	  // Above it only a jump reaches.

		// How far from the middle of a player a ball that high can be taken down: a foot goes further
		// than a thigh, and nobody has a chest on a stick.
		float TakeReach(float high) { return high < 0.45f ? 0.66f : (high < 1.45f ? 0.50f : 0.42f); }

		glm::vec2 RightOf(const glm::vec2& way) { return { -way.y, way.x }; }

	} // namespace

	// The ball rolls free at this player's feet; anything else holds it to a path (Carry).
	bool MatchCore::AtFeet(const Runner& runner) const
	{
		switch (runner.Doing)
		{
		case Action::Move:
		case Action::Jockey:
		case Action::ChargeShot:
		case Action::Trap:
		case Action::Stumble:
		case Action::KeeperReady:
		case Action::ShortPass:
		case Action::LongPass:
		case Action::Shot:
		case Action::Finesse:
		case Action::Chip:
		case Action::Volley:
		case Action::Header:
		case Action::BicycleKick:
			return true;
		default:
			return false;
		}
	}

	Body MatchCore::Shape(const Runner& runner) const
	{
		BodyState state;
		state.At = runner.At;
		state.Velocity = runner.Velocity;
		state.Way = runner.Way;
		state.Height = runner.Height;
		state.Heading = runner.Heading;
		state.Stride = runner.Stride;
		state.Doing = runner.Doing;
		state.Variant = runner.Variant;
		state.Share = runner.Time / std::max(runner.Length, 0.01f);
		state.Contact = runner.Contact;
		state.RightFoot = runner.RightFoot;
		return BodyOf(state);
	}

	void MatchCore::Knocked(Runner& runner, const glm::vec3& blow, Part where)
	{
		runner.Blow = blow;
		runner.BlowAge = 0.0f;
		runner.BlowPart = where;
	}

	// Knocked, this hard (m/s): a wobble, a stumble or a fall.
	void MatchCore::Bump(Runner& runner, float hard, const glm::vec2& push, int by)
	{
		if (Now != Phase::Play || runner.BumpWait > 0.0f || runner.Iron > 0.0f || runner.Down() || hard < 1.3f)
		{
			return;
		}

		const bool friendly = by >= 0 && TeamOf(by) == runner.Team;
		runner.BumpWait = 0.35f;
		runner.Balance -= (hard - 1.1f) * (friendly ? 0.05f : 0.13f) * std::sqrt(Tune(Slider::HitForce)) / Tune(Slider::Balance, runner.Team);

		if (hard > 1.8f)
		{
			TellAt(MatchEventKind::Bump, Ground(runner.At, 1.0f), runner.Index, by, Saturate(hard / 7.0f));
		}

		if (runner.Safe > 0.0f || !runner.Free() || runner.Kind == Role::Keeper)
		{
			return;
		}

		if (!friendly && hard > 4.6f && runner.Balance < 0.35f)
		{
			Floor(runner, push, 0.12f, by);
		}
		else if (runner.Balance < 0.30f && !friendly)
		{
			Begin(runner, Action::Stumble, 0.34f + 0.22f * Saturate(1.0f - runner.Balance), 0.5f);
			runner.Charge = runner.SuperHold = 0.0f;
			runner.Safe = 1.0f;
		}
	}

	void MatchCore::Separate()
	{
		const auto there = [](const Runner& runner) { return runner.Playing() && runner.Height <= 1.0f && runner.Ghost <= 0.0f; };
		const auto hurt = [](const Runner& runner) { return runner.Doing == Action::Agony || runner.Doing == Action::GetUp; };
		constexpr float HurtRoom = 1.15f;
		const auto lying = [](const Runner& runner) { return (runner.Doing == Action::KnockDown && runner.Height < 0.3f) || (runner.Doing == Action::SlideTackle && runner.Struck); };

		for (int a = 0; a < MaxPlayers; ++a)
		{
			Runner& one = R(a);

			if (!there(one))
			{
				continue;
			}

			for (int b = a + 1; b < MaxPlayers; ++b)
			{
				Runner& two = R(b);

				if (!there(two))
				{
					continue;
				}

				const glm::vec2 gap = two.At - one.At;
				const float d = Length(gap);

				// Room round somebody who rolls about or gets up while play is stopped.
				if (Now == Phase::Stoppage && d < HurtRoom && hurt(one) != hurt(two))
				{
					Runner& up = hurt(one) ? two : one;
					const glm::vec2 off = (hurt(one) ? 1.0f : -1.0f) * Unit(gap, { 0.0f, 1.0f });
					up.At += off * std::min(HurtRoom - d, 0.05f);
					up.Velocity -= off * std::min(0.0f, glm::dot(up.Velocity, off));
					continue;
				}

				if (d >= 2.0f * BodyRadius)
				{
					continue;
				}

				if (lying(one) != lying(two))
				{
					// Over somebody on the ground: hurdled, or not.
					Runner& up = lying(one) ? two : one;
					const float pace = Length(up.Velocity);

					if (Now == Phase::Play && up.Free() && up.BumpWait <= 0.0f && up.Safe <= 0.0f && up.Iron <= 0.0f && d < 0.55f && pace > 3.5f)
					{
						up.BumpWait = 0.8f;

						if (Dice.Chance(0.30f - 0.0025f * up.Stats.Agility + 0.025f * pace))
						{
							up.Balance -= 0.5f;
							TellAt(MatchEventKind::Trip, Ground(up.At), up.Index, lying(one) ? one.Index : two.Index, Saturate(pace / 9.0f));

							if (pace > 6.5f && Dice.Chance(0.35f))
							{
								Floor(up, Unit(up.Velocity), 0.10f, -1);
							}
							else
							{
								Begin(up, Action::Stumble, 0.5f, 0.5f);
								up.Safe = 1.0f;
							}
						}
					}

					continue;
				}

				if (one.Down() || two.Down())
				{
					continue;
				}

				const glm::vec2 n = Unit(gap, { 0.0f, 1.0f });
				const float s1 = one.Stats.Strength * Tune(Slider::Strength, one.Team) * (one.Index == Taker && Now != Phase::Play ? 50.0f : 1.0f);
				const float s2 = two.Stats.Strength * Tune(Slider::Strength, two.Team) * (two.Index == Taker && Now != Phase::Play ? 50.0f : 1.0f);
				const float share = s2 / std::max(s1 + s2, 1.0f); // How much of it the first one moves.
				const float depth = 2.0f * BodyRadius - d;
				one.At -= n * depth * share;
				two.At += n * depth * (1.0f - share);
				const float closing = -glm::dot(two.Velocity - one.Velocity, n);

				if (closing > 0.0f)
				{
					// Shoulders give a little back.
					const float change = closing * (closing > 2.0f ? 1.18f : 0.75f);
					one.Velocity -= n * change * share;
					two.Velocity += n * change * (1.0f - share);

					if (int first = 0, second = 0; closing > 1.3f && Now == Phase::Play)
					{
						// Which part of each: legs that catch cost more balance than shoulders that lean.
						float in = 0.0f;
						glm::vec3 way(0.0f);

						if (DeepestPair(Shape(one), Shape(two), first, second, in, way))
						{
							const auto low = [](int part) { return part >= static_cast<int>(Part::LegL); };
							Knocked(one, Ground(-n * closing * share), static_cast<Part>(first));
							Knocked(two, Ground(n * closing * (1.0f - share)), static_cast<Part>(second));

							if (low(first) && low(second) && one.Team != two.Team && closing > 2.5f)
							{
								one.Balance -= 0.05f * closing * share;
								two.Balance -= 0.05f * closing * (1.0f - share);
							}
						}
					}

					Bump(one, closing * share * 1.6f, -n, two.Index);
					Bump(two, closing * (1.0f - share) * 1.6f, n, one.Index);
				}

				KeepIn(one);
				KeepIn(two);
			}
		}
	}

	// A free ball against whoever stands in its way and has not played it: head, chest, thigh or shin.
	void MatchCore::BodyBlocks(const glm::vec3& before)
	{
		const glm::vec2 from = Flat(before);
		const glm::vec2 to = Flat(Ball.Position);
		int who = -1;
		PartHit first;
		Body struck;
		Everyone(
			[&](Runner& runner)
			{
				if (runner.Index == Owner || runner.Ghost > 0.0f || (Owner >= 0 && Length(Flat(Ball.Velocity) - runner.Velocity) < 2.5f))
				{
					return;
				}

				if ((runner.Index == LastTouch && KickAge < 0.3f) || runner.Doing == Action::ThrowIn || runner.Doing == Action::SuperCharge || Dist(runner.At, glm::mix(from, to, NearestShare(from, to, runner.At))) > 2.2f)
				{
					return;
				}

				if (runner.Kind == Role::Keeper && (runner.Doing == Action::KeeperDive || runner.Doing == Action::KeeperSmother || runner.Doing == Action::KeeperCatch) && runner.NoTouch > 0.0f)
				{
					return; // Through the hands: it has been dealt with.
				}

				const Body body = Shape(runner);
				PartHit hit;

				// Just played, and somebody is right on top of it: only a leg squarely in the way stops that.
				const bool sneaks = KickAge < 0.13f && LastTouch >= 0 && TeamOf(LastTouch) != runner.Team && runner.Doing != Action::StandTackle && runner.Doing != Action::SlideTackle;

				if (FirstTouched(body, before, Ball.Position, sneaks ? 0.01f : Ball.Radius, hit) && (who < 0 || hit.Share < first.Share))
				{
					who = runner.Index;
					struck = body;
					hit.What = &struck[static_cast<std::size_t>(hit.What->Which)];
					first = hit;
				}
			});

		if (who < 0)
		{
			return;
		}

		Runner& runner = R(who);
		const Limb& limb = *first.What;
		const bool shot = Shooter >= 0 && TeamOf(Shooter) != runner.Team;

		if (SuperShot)
		{
			if (runner.Kind != Role::Keeper && shot)
			{
				Knocked(runner, Ball.Velocity * 0.4f, limb.Which);
				Floor(runner, Unit(Flat(Ball.Velocity)), 0.9f, Shooter, true); // It goes through people.
			}

			return;
		}

		const glm::vec3 part = Ground(runner.Velocity) + limb.Speed * first.Along;
		const glm::vec3 past = Ball.Velocity - part;
		const float into = -glm::dot(past, first.Normal);

		if (into <= 0.05f)
		{
			return;
		}

		const float speed = glm::length(past);
		// Off the round of what it hit, with what that gives back, and as much of the rest as skin and cloth let slip.
		const glm::vec3 along = past + first.Normal * into;
		glm::vec3 off = part + along * SlideOf(limb.Which) + first.Normal * into * BounceOf(limb.Which);
		off.y = std::min(off.y, 9.0f);
		Ball.Velocity = off;
		Ball.Position = first.Point - first.Normal * std::max(0.0f, first.Depth - 0.05f); // The rest of the way out it flies.
		Ball.Position.y = std::max(Ball.Position.y, Ball.Radius);
		Ball.Spin = glm::mix(Ball.Spin, glm::cross(first.Normal, along) / Ball.Radius, 0.4f);
		runner.NoTouch = std::max(runner.NoTouch, 0.12f);
		PathAge = 1.0f;

		if (into > 7.0f)
		{
			Knocked(runner, -first.Normal * into * 0.25f, limb.Which);
		}

		if (shot && speed > 9.0f)
		{
			Tell(MatchEventKind::Block, runner.Index, Shooter, Saturate(speed / 30.0f), static_cast<int>(limb.Which));

			if (runner.Free() && runner.Kind != Role::Keeper && (Heat > 0.7f || speed > 25.0f) && runner.Safe <= 0.0f)
			{
				Begin(runner, Action::Stumble, 0.5f, 0.5f);
			}
		}
		else if (speed > 3.0f)
		{
			TellAt(MatchEventKind::Deflection, Ball.Position, runner.Index, LastTouch, Saturate(speed / 24.0f), static_cast<int>(limb.Which));
		}

		if (Shooter >= 0)
		{
			// Still going in, off somebody's knee: the keeper has to start again.
			const float side = Pitch::Side(TeamOf(Shooter));
			Runner& keeper = R(PlayerIndex(1 - TeamOf(Shooter), 0));

			if (side * Ball.Velocity.x > 6.0f)
			{
				keeper.Reacting = false;
				keeper.Reaction = 0.0f;
			}
			else
			{
				Shooter = -1;
			}
		}

		if (Owner >= 0)
		{
			Runner& had = R(Owner);
			Loose(&had);
			had.NoTouch = 0.06f; // Whoever is quicker.
		}

		LastTouch = runner.Index;
		LastTeam = runner.Team;
		Burning = false;
	}

	// Somebody else's foot gets to a ball that is being dribbled.
	void MatchCore::Contest(Runner& owner)
	{
		const glm::vec2 ball = Flat(Ball.Position);

		if (Ball.Position.y - Ball.Radius > 0.6f || owner.TouchWait < 0.09f)
		{
			return;
		}

		const float mine = Dist(ball, owner.At);
		Runner* thief = nullptr;
		float nearest = 0.54f * std::sqrt(Tune(Slider::TackleReach, 1 - owner.Team));
		Each(1 - owner.Team,
			[&](Runner& other)
			{
				const float d = Dist(other.At, ball);

				if (d > nearest || !other.Free() || other.NoTouch > 0.0f || other.Hesitation > 0.0f || other.Height > 0.3f)
				{
					return;
				}

				// A body in between shields it.
				if (const float share = NearestShare(other.At, ball, owner.At); share < 0.98f && Dist(other.At + (ball - other.At) * share, owner.At) < 0.38f)
				{
					return;
				}

				nearest = d;
				thief = &other;
			});

		if (!thief)
		{
			return;
		}

		const float d = nearest;
		const float edge = mine - d - 0.14f + 0.0045f * (thief->Stats.Defending - owner.Stats.Technique) + 0.17f * Dice.Bell() - (owner.Tight ? 0.10f : 0.0f);
		thief->NoTouch = 0.28f;

		if (edge < -0.12f)
		{
			return; // Not quite.
		}

		Loose(&owner);
		owner.NoTouch = 0.22f;

		if (edge > 0.24f)
		{
			++Stats[static_cast<std::size_t>(thief->Team)].Tackles;
			++Numbers[static_cast<std::size_t>(thief->Index)].Tackles;
			Tell(MatchEventKind::Tackle, thief->Index, owner.Index, 0.3f);
			Ball.Velocity = Ground(thief->Velocity * 0.8f + Unit(ball - thief->At) * 1.2f);
			thief->NoTouch = 0.0f;
			Own(*thief, true);
			return;
		}

		// Both had something on it.
		const glm::vec2 way = Unit(Unit(ball - thief->At) + Unit(ball - owner.At) + (thief->Velocity + owner.Velocity) * 0.12f + glm::vec2(Dice.Bell(), Dice.Bell()) * 0.35f);
		Ball.Velocity = Ground(way * Dice.Range(2.6f, 6.0f), Dice.Chance(0.35f) ? Dice.Range(0.8f, 2.6f) : 0.0f);
		LastTouch = thief->Index;
		LastTeam = thief->Team;
		TellAt(MatchEventKind::Deflection, Ball.Position, thief->Index, owner.Index, 0.25f);
	}

	// The next touch, if it is time for one and the ball is where a foot can get to it.
	void MatchCore::Dribble(Runner& owner)
	{
		const glm::vec2 ball = Flat(Ball.Position);
		const glm::vec2 rel = ball - owner.At;
		const float d = Length(rel);
		const float speed = Length(owner.Velocity);
		const float high = Ball.Position.y - Ball.Radius - owner.Height;

		if (d > (speed > 6.0f ? 2.7f : 2.1f) || high > 2.8f)
		{
			Loose(&owner);
			owner.NoTouch = 0.0f; // Got away; it is there to be run after.
			return;
		}

		const bool feet = owner.Doing == Action::Move || owner.Doing == Action::ChargeShot || owner.Doing == Action::Trap || owner.Doing == Action::Jockey || owner.Doing == Action::KeeperReady;

		if (!feet || d > FootReach || high > 0.65f)
		{
			return;
		}

		const float want = Length(owner.Wish);
		const float technique = owner.Kind == Role::Keeper ? 45.0f : owner.Stats.Technique;
		const bool charging = owner.Doing == Action::ChargeShot;
		const bool stop = want < 0.4f;
		// A turn is taken short, whatever the speed: the ball first, then the legs.
		const bool turning = !stop && speed > 2.0f && glm::dot(owner.Wish / std::max(want, 0.01f), owner.Velocity / speed) < 0.72f;
		const bool rush = owner.Sprinting && speed > 5.5f && !owner.Tight && !turning;
		const float length = Tune(Slider::TouchLength, owner.Team);
		// How long until the next one, and how far in front it should be by then.
		const float ahead = stop ? 0.30f : (owner.Tight || charging ? 0.26f : (turning ? 0.36f : (rush ? 0.84f - 0.0022f * technique : 0.44f) * std::sqrt(length)));
		const float lead = stop ? 0.40f : 0.44f + (rush ? 0.30f : (owner.Tight ? 0.0f : 0.012f * speed)) * length;
		const float least = owner.Tight || charging || turning ? 0.15f : (rush ? 0.30f : 0.20f);

		if (owner.TouchWait < least)
		{
			return;
		}

		const glm::vec2 way = stop ? HeadingVector(owner.Heading) : owner.Wish / want;
		glm::vec2 change = owner.Wish - owner.Velocity;
		const float most = 20.0f * ahead;
		change *= Length(change) > most ? most / Length(change) : 1.0f;
		const glm::vec2 then = owner.At + (owner.Velocity + change * 0.5f) * ahead + way * lead;
		glm::vec2 kick = (then - ball) / ahead;
		const float roll = Length(kick);
		kick += Unit(kick) * (roll > 0.3f ? 0.5f * (1.1f + 0.17f * roll) * World.Grip * ahead : 0.0f);
		const glm::vec2 now = Flat(Ball.Velocity);
		const float off = Length(kick - now);

		if (off < (stop ? 0.45f : 0.8f + 0.10f * speed) && glm::dot(rel, way) > 0.12f)
		{
			return; // Rolling nicely.
		}

		// A foot turns a rolling ball, it does not teleport it: some of the way it was going stays in it.
		const float turn = Length(now) > 0.5f && roll > 0.5f ? std::abs(WrapAngle(HeadingOf(kick) - HeadingOf(now))) / Pi : 0.0f;
		const float grab = std::clamp(0.80f + 0.0019f * technique - 0.16f * turn * Saturate(speed / 8.0f), 0.62f, 0.99f);
		const float shaky = 1.0f + 1.3f * (1.0f - owner.Balance) + 0.45f * Pressure(owner) + 0.6f * turn + 0.35f * World.Wet + (1.0f - owner.Freshness);
		const float error = (0.10f + 0.042f * speed + (rush ? 0.0032f * speed * speed : 0.0f)) * (1.50f - 0.0098f * technique) * Tune(Slider::TouchError, owner.Team) * shaky * (owner.Tight ? 0.65f : 1.0f) * (owner.Flying > 0.0f ? 0.3f : 1.0f);
		const glm::vec2 out = kick + (now - kick) * (1.0f - grab) + glm::vec2(Dice.Bell(), Dice.Bell()) * error;
		Ball.Velocity = Ground(out, high > 0.08f ? std::min(Ball.Velocity.y, 0.0f) * 0.25f : (Dice.Chance(0.05f) ? 0.9f : 0.0f));
		owner.TouchWait = 0.0f;
		owner.RightFoot = Cross(HeadingVector(owner.Heading), rel) + 0.12f * (std::fmod(owner.TouchPhase, 2.0f) < 1.0f ? 1.0f : -1.0f) >= 0.0f;
		owner.TouchPhase += 1.0f;
		LastTouch = owner.Index;
		LastTeam = owner.Team;

		if (roll > 1.0f)
		{
			Tell(MatchEventKind::Touch, owner.Index, -1, Saturate(roll / 9.0f));
		}
	}

	void MatchCore::KnockOn(Runner& runner, const glm::vec2& way)
	{
		const float speed = Length(runner.Velocity);
		const float loose = (1.45f - 0.0095f * runner.Stats.Technique) * Tune(Slider::TouchError, runner.Team);
		const float pace = speed * 0.95f + 3.9f + 0.6f * loose * Dice.Bell();
		const glm::vec2 out = way * pace + RightOf(way) * (0.75f * loose * Dice.Bell());
		Loose(&runner);
		runner.NoTouch = 0.22f;
		Ball.Velocity = Ground(out, Dice.Range(0.0f, 0.7f));
		Ball.Spin = glm::vec3(0.0f);
		LastTouch = runner.Index;
		LastTeam = runner.Team;
		PassFrom = PassTo = -1;
		Tell(MatchEventKind::Touch, runner.Index, -1, 0.9f);
	}

	void MatchCore::PopUp(Runner& runner, const glm::vec2& on)
	{
		const float loose = (1.45f - 0.0095f * runner.Stats.Technique) * Tune(Slider::TouchError, runner.Team);
		Loose(&runner);
		runner.NoTouch = 0.30f;
		Ball.Position.y = std::max(Ball.Position.y, Ball.Radius + 0.05f);
		const float height = std::max(0.0f, Ball.Position.y - Ball.Radius);
		const float up = std::sqrt(std::max(4.0f, 2.0f * 9.81f * Tune(Slider::Gravity) * std::max(0.3f, 1.95f - height))) + 0.30f * loose * Dice.Bell();
		Ball.Velocity = Ground(on + glm::vec2(Dice.Bell(), Dice.Bell()) * 0.28f * loose, up);
		Ball.Spin = glm::vec3(0.0f);
		LastTouch = runner.Index;
		LastTeam = runner.Team;
		PassFrom = PassTo = -1;
		Tell(MatchEventKind::Trap, runner.Index, -1, 0.35f);

		if (runner.Free())
		{
			Begin(runner, Action::Trap, 0.18f, 0.1f, height > 1.0f ? 2 : (height > 0.45f ? 1 : 0));
		}
	}

	// Taking it down: the better the touch, the less of its speed is left in it.
	bool MatchCore::TryReceive(Runner& runner)
	{
		const float high = Ball.Position.y - Ball.Radius - runner.Height;
		const glm::vec2 past = Flat(Ball.Velocity) - runner.Velocity;
		const float speed = glm::length(Ball.Velocity - Ground(runner.Velocity));
		const bool enemy = LastTeam != runner.Team;

		if (SuperShot || (Shooter >= 0 && ShotAge < 3.0f && speed > 11.0f && enemy))
		{
			return false; // Nobody takes that down. A body may stop it.
		}

		// First time, if that was asked for.
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];

		if (side.Controlled == runner.Index && side.Buffered != Do::Nothing && !runner.Down())
		{
			return true; // ReadPerson strikes it this very tick.
		}

		const bool person = side.Controlled == runner.Index && Setup.Controls[static_cast<std::size_t>(runner.Team)] == Control::Person && runner.Kind != Role::Keeper;

		if (person && !enemy && PassFrom >= 0 && side.Before.Driven && !side.Before.Chip && !side.Before.Pass && !side.Before.Shoot)
		{
			runner.NoTouch = 0.45f; // Over it, or past it: somebody else's.
			PassTo = -1;
			return false;
		}

		if (person && side.Before.Chip && !side.Before.Driven && !runner.Down())
		{
			if (PassFrom >= 0 && PassFrom != runner.Index && TeamOf(PassFrom) == runner.Team)
			{
				Completed(runner);
			}

			const glm::vec2 way = Length(side.Before.Move) > 0.3f ? Unit(side.Before.Move) * 1.3f : HeadingVector(runner.Heading) * 0.3f;
			PopUp(runner, runner.Velocity * 0.8f + way);
			return true;
		}

		const float technique = runner.Kind == Role::Keeper ? 50.0f : runner.Stats.Technique;
		const float hard = speed / (15.0f + 0.16f * technique) + (high > 0.5f ? 0.14f : 0.0f) + (high > 1.5f ? 0.12f : 0.0f) + (PassTo == runner.Index ? -0.18f : 0.10f) + 0.12f * World.Wet + 0.35f * (1.0f - runner.Balance)
			+ 0.12f * Pressure(runner);
		const float error = Tune(Slider::TouchError, runner.Team);
		const float left = std::clamp(0.04f + std::max(0.0f, hard - 0.34f) * 0.42f * error + 0.055f * Dice.Bell() * (1.5f - 0.01f * technique) * error, 0.0f, 0.75f);
		// Into the stride, the way the player wants to go.
		const glm::vec2 way = Length(runner.Wish) > 0.4f ? Unit(runner.Wish) : HeadingVector(runner.Heading);
		const glm::vec2 on = runner.Velocity * 0.92f + way * (Length(runner.Wish) > 0.4f ? 1.1f : 0.2f);
		const float shake = (0.12f + 0.028f * speed) * (1.45f - 0.0095f * technique) * error;
		const glm::vec2 now = on + past * left + glm::vec2(Dice.Bell(), Dice.Bell()) * shake;
		Ball.Velocity = Ground(now, high > 0.35f ? std::clamp(Ball.Velocity.y * 0.15f, -1.0f, 0.6f) : left * speed * Dice.Range(0.0f, 0.35f));
		Ball.Spin *= 0.2f;
		const bool heavy = left * speed > 3.2f;

		if (speed > 5.0f || high > 0.35f)
		{
			Tell(MatchEventKind::Trap, runner.Index, -1, Saturate(speed / 22.0f), heavy ? 1 : 0);

			if (runner.Free() && runner.Doing != Action::KeeperReady)
			{
				Begin(runner, Action::Trap, high > 1.0f ? 0.30f : 0.18f, 0.1f, high > 1.0f ? 2 : (high > 0.45f ? 1 : 0));
			}
		}

		runner.TouchWait = 0.0f;
		Own(runner, false);
		return true;
	}

	// Held: in the hands, or on the path of a trick.
	void MatchCore::Carry(Runner& owner, float dt)
	{
		const glm::vec2 way = HeadingVector(owner.Heading);
		glm::vec3 want(0.0f);
		float rate = 20.0f + 0.12f * owner.Stats.Technique;

		if (owner.Doing == Action::ThrowIn)
		{
			Ball.Position = Ground(owner.At + way * Mix(0.05f, 0.35f, Saturate(owner.Time / std::max(0.05f, owner.Length * owner.Contact))), 2.05f);
			Ball.Velocity = glm::vec3(0.0f);
			return;
		}

		if (owner.Doing == Action::KeeperHold || owner.Doing == Action::KeeperThrow || owner.Doing == Action::KeeperPunt || owner.Doing == Action::KeeperCatch || owner.Doing == Action::KeeperDive
			|| owner.Doing == Action::KeeperSmother)
		{
			const bool low = owner.Doing == Action::KeeperDive || owner.Doing == Action::KeeperSmother;
			want = Ground(owner.At + way * (low ? 0.25f : 0.38f), low ? 0.35f : 1.12f);

			if (owner.Doing == Action::KeeperDive)
			{
				want = Ground(owner.At + owner.Way * 0.9f, std::max(0.25f, owner.Height + 0.35f));
			}


			if (owner.Doing == Action::KeeperThrow)
			{
				// Up and back, and to where it leaves the hand.
				const float t = Saturate(owner.Time / std::max(0.05f, owner.Length * owner.Contact));
				want = Ground(owner.At + way * Mix(0.30f, 0.45f, t), Mix(1.12f, 1.5f, t));
			}
			else if (owner.Doing == Action::KeeperPunt)
			{
				// Dropped onto the foot.
				const float t = Saturate(owner.Time / std::max(0.05f, owner.Length * owner.Contact));
				want = Ground(owner.At + way * Mix(0.38f, 0.62f, t), Mix(1.12f, 0.55f, t * t));
			}

			rate = 30.0f;
		}
		else if (owner.Doing == Action::Skill)
		{
			const SkillShape& shape = ShapeOf(owner.Variant);
			const float share = Saturate(owner.Time / owner.Length);
			float lead = Mix(0.42f, shape.Lead, share);
			float side = 0.0f;

			switch (static_cast<SkillMove>(owner.Variant))
			{
			case SkillMove::DragBack:
				lead = Mix(0.45f, -0.45f, SmoothStep(0.1f, 0.8f, share));
				break;
			case SkillMove::Rainbow:
			case SkillMove::HeelFlick:
				lead = share < 0.2f ? Mix(0.4f, -0.3f, share * 5.0f) : Mix(-0.3f, shape.Lead, (share - 0.2f) / 0.8f);
				break;
			case SkillMove::ElasticoOut:
				side = owner.Lean * (share < 0.4f ? -0.5f * share / 0.4f : Mix(-0.5f, 0.5f, (share - 0.4f) / 0.6f));
				break;
			case SkillMove::Roulette:
				side = owner.Lean * 0.3f * std::sin(share * 2.0f * Pi);
				lead = 0.42f + 0.2f * std::cos(share * 2.0f * Pi);
				break;
			case SkillMove::BallRoll:
				side = owner.Lean * 0.35f * std::sin(share * Pi);
				break;
			case SkillMove::WallPop:
			{
				// Off the nearer boards and back to the feet.
				const float wall = owner.At.y > 0.0f ? Field.HalfWidth - Ball.Radius : -Field.HalfWidth + Ball.Radius;
				const float out = share < 0.45f ? share / 0.45f : 1.0f - (share - 0.45f) / 0.55f;
				want = Ground(owner.At + way * lead, Ball.Radius);
				want.z = Mix(want.z, wall, out);

				if (share >= 0.45f && !owner.Struck)
				{
					owner.Struck = true;
					TellAt(MatchEventKind::WallHit, want, -1, -1, 9.0f);
				}

				break;
			}
			default:
				break;
			}

			if (static_cast<SkillMove>(owner.Variant) != SkillMove::WallPop)
			{
				const float arc = shape.Lift > 0.0f ? 4.0f * Saturate((share - 0.15f) / 0.8f) * (1.0f - Saturate((share - 0.15f) / 0.8f)) : 0.0f;
				want = Ground(owner.At + way * lead + RightOf(way) * side, Ball.Radius + shape.Lift * arc);
			}

			rate = 34.0f;
		}
		else
		{
			// Raised off the grass with the player, or at rest in front of whoever is busy with something else.
			want = Ground(owner.At + way * 0.42f, Ball.Radius + owner.Height);
		}

		// Not through the boards, but over the line between the posts by all means.
		const float r = Ball.Radius + 0.01f;

		if (Field.Walls || std::abs(want.z) < Field.GoalHalfWidth)
		{
			const bool mouth = std::abs(want.z) < Field.GoalHalfWidth - r && want.y < Field.GoalHeight;
			const float most = mouth ? Field.HalfLength + 1.0f : Field.HalfLength - r;
			want.x = std::clamp(want.x, -most, most);
			want.z = Field.Walls ? std::clamp(want.z, -Field.HalfWidth + r, Field.HalfWidth - r) : want.z;
		}

		if (Field.Walls && Field.CornerRadius > r)
		{
			// The corners are round.
			const glm::vec2 past(std::abs(want.x) - Field.HalfLength + Field.CornerRadius, std::abs(want.z) - Field.HalfWidth + Field.CornerRadius);

			if (const float out = Length(past) + r - Field.CornerRadius; past.x > 0.0f && past.y > 0.0f && out > 0.0f)
			{
				const glm::vec2 back = Unit(past) * out;
				want.x -= std::copysign(back.x, want.x);
				want.z -= std::copysign(back.y, want.z);
			}
		}

		const glm::vec3 before = Ball.Position;
		// Drawn in as fast as arms and feet are, on top of how the player moves. Never whipped across.
		const glm::vec3 along = Ground(owner.Velocity) * dt;
		glm::vec3 pull = (want - Ball.Position - along) * std::min(1.0f, rate * dt);
		const float most = (owner.Doing == Action::Skill ? 13.0f : 7.5f) * dt;
		pull *= glm::length(pull) > most ? most / glm::length(pull) : 1.0f;
		Ball.Position += along + pull;
		Ball.Position.y = std::max(Ball.Position.y, Ball.Radius);
		Ball.Velocity = (Ball.Position - before) / std::max(dt, 1.0e-4f);

		if (Ball.Position.y <= Ball.Radius + 0.02f)
		{
			Ball.Spin = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), Ball.Velocity) / Ball.Radius;
		}

		if (Dist(Flat(Ball.Position), owner.At) > 2.4f)
		{
			Loose(&owner);
		}
	}

	void MatchCore::StepBallInPlay(float dt)
	{
		AssistAge += dt;
		ShotAge += dt;
		KickAge += dt;
		HeatRest -= dt;
		Heat = HeatRest <= 0.0f ? std::max(0.0f, Heat - 0.085f * dt) : Heat;

		for (Side& side : Sides)
		{
			side.ReceiverLeft -= dt;
		}

		// Through the line with it still at the feet, or in the arms.
		const auto walkedIn = [&](int team)
		{
			if (Owner >= 0 && TeamOf(Owner) == team)
			{
				Shooter = Owner;
				ShotCounted = false;
				++Stats[static_cast<std::size_t>(team)].Shots;
				++Numbers[static_cast<std::size_t>(Owner)].Shots;
				Stats[static_cast<std::size_t>(team)].ExpectedGoals += 0.9f;
			}
		};

		if (Owner >= 0)
		{
			Runner& owner = R(Owner);
			owner.TouchWait += dt;
			Stats[static_cast<std::size_t>(owner.Team)].Possession += TickSeconds;

			if (!AtFeet(owner))
			{
				Carry(owner, dt);

				if (const int team = GoalAt(Ball, Field); team >= 0 && Owner >= 0)
				{
					walkedIn(team);
					ScoreGoal(team);
				}

				return;
			}
		}

		BallHits hits;
		const glm::vec3 before = Ball.Position;
		StepBall(Ball, World, dt, &hits);

		for (int i = 0; i < hits.Count; ++i)
		{
			const BallHit& hit = hits.List[static_cast<std::size_t>(i)];

			switch (hit.What)
			{
			case BallContact::Ground:
				if (hit.Speed > 1.4f)
				{
					TellAt(MatchEventKind::Bounce, hit.Position, -1, -1, hit.Speed);
				}

				break;
			case BallContact::Wall:
			case BallContact::Netting:
				TellAt(MatchEventKind::WallHit, hit.Position, -1, -1, hit.Speed, hit.What == BallContact::Netting ? 1 : 0);
				PathAge = 1.0f;

				if (Shooter >= 0 && ShotAge < 2.2f && !ShotNear && std::abs(std::abs(hit.Position.x) - Field.HalfLength) < 0.5f && std::abs(hit.Position.z) < Field.GoalHalfWidth + 1.6f
					&& hit.Position.y < Field.GoalHeight + 1.6f && hit.Position.x * Pitch::Side(TeamOf(Shooter)) > 0.0f)
				{
					ShotNear = true;
					TellAt(MatchEventKind::NearMiss, hit.Position, Shooter, -1, ShotChance);
				}

				SuperShot = false; // Spent on the boards.
				break;
			case BallContact::Post:
				TellAt(MatchEventKind::PostHit, hit.Position, Shooter, -1, hit.Speed);
				PathAge = 1.0f;

				if (Shooter >= 0)
				{
					Runner& keeper = R(PlayerIndex(1 - TeamOf(Shooter), 0));
					keeper.Reacting = false; // Where to now?
				}

				break;
			case BallContact::GoalNet:
				TellAt(MatchEventKind::NetHit, hit.Position, -1, -1, hit.Speed);
				break;
			}
		}

		if (const int team = GoalAt(Ball, Field); team >= 0)
		{
			walkedIn(team);
			ScoreGoal(team);
			return;
		}

		if (Owner >= 0)
		{
			BodyBlocks(before);

			if (Owner >= 0)
			{
				Contest(R(Owner));
			}

			if (Owner >= 0 && Now == Phase::Play && AtFeet(R(Owner)))
			{
				Dribble(R(Owner));
			}

			return;
		}

		PathAge += dt;

		if (PathAge > 0.12f)
		{
			PredictBall(Path, Ball, World);
			PathAge = 0.0f;
		}

		// Whoever is nearest gets the first word.
		std::array<std::pair<float, int>, MaxPlayers> near{};
		int count = 0;
		Everyone(
			[&](Runner& runner)
			{
				if (runner.NoTouch > 0.0f || runner.Down() || runner.Doing == Action::Celebrate)
				{
					return;
				}

				const glm::vec2 path0 = Flat(before);
				const glm::vec2 path1 = Flat(Ball.Position);
				const float d = Dist(runner.At, glm::mix(path0, path1, NearestShare(path0, path1, runner.At)));
				const float high = Ball.Position.y - runner.Height;
				const float pace = glm::length(Ball.Velocity);

				if (runner.Team != LastTeam && pace > 5.0f && runner.Kind != Role::Keeper)
				{
					// Somebody else's pass: a leg has to be stuck out in time, and in front of it.
					const glm::vec2 to = runner.At - path0;

					if (d > 0.62f || high > HeadHeight + 0.35f || glm::dot(to, Flat(Ball.Velocity)) <= 0.0f)
					{
						return;
					}

					const float odds = (KickAge < 0.16f ? 0.38f : 0.92f) + 0.003f * (runner.Stats.Defending - 60.0f) - 0.022f * std::max(0.0f, pace - 9.0f) - 0.35f * std::max(0.0f, d - 0.3f);

					if (!(Shooter >= 0) && !Dice.Chance(odds))
					{
						runner.NoTouch = 0.35f;
						return;
					}
				}

				float reach = TakeReach(high - Ball.Radius) + (PassTo == runner.Index ? 0.10f : 0.0f) + Ball.Radius - BallRadius;
				const bool hands = runner.Kind == Role::Keeper && MayHandle(runner, Ball.Position);
				reach += hands && (runner.Doing == Action::KeeperDive || runner.Doing == Action::KeeperCatch) ? 1.6f : 0.0f;
				reach += hands ? 0.35f : 0.0f;

				if (d < reach && high < (hands ? 2.9f : HeadHeight + 0.35f))
				{
					near[static_cast<std::size_t>(count++)] = { d, runner.Index };
				}
			});
		std::sort(near.begin(), near.begin() + count);

		for (int i = 0; i < count && Owner < 0 && Now == Phase::Play; ++i)
		{
			Runner& runner = R(near[static_cast<std::size_t>(i)].second);

			if (runner.Kind == Role::Keeper && !runner.Upfield && MayHandle(runner, Ball.Position))
			{
				// Hands. A dive or a catch has its own moment (StepDive).
				const bool idle = runner.Free() || runner.Doing == Action::GetUp;

				if (idle && TrySave(runner, Ground(runner.At, 1.0f + runner.Height), 0.95f))
				{
					break;
				}

				continue;
			}

			const bool busy = !runner.Free() && runner.Doing != Action::Stumble && runner.Doing != Action::StandTackle;

			if (busy)
			{
				continue;
			}

			// A header is won in the air by the taller timing: a jump, if it is above the head.
			const float high = Ball.Position.y - runner.Height;

			if (high > HeadHeight)
			{
				if (runner.Height <= 0.01f && Ball.Velocity.y < 2.0f && Dice.Chance(0.2f))
				{
					runner.Rise = 3.4f;
				}

				continue;
			}

			if (TryReceive(runner))
			{
				break;
			}
		}

		if (Owner < 0 && Now == Phase::Play)
		{
			BodyBlocks(before);
		}
	}

} // namespace SuperStrikers
