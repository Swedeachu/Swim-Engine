#include "Sim/MatchCore.h"

namespace SuperStrikers
{

	namespace
	{

		constexpr float LongestGoal = 25.0f; // If nobody ever says that the replay is over.
		constexpr float KeepAway = 3.6f;	 // From a dead ball.
		constexpr float SuddenThin = 45.0f;	 // Each side loses a player this often in sudden death.
		constexpr float SinBinSeconds = 30.0f;

		CardColor Next(CardColor due, const Runner& runner, const MatchRules& rules)
		{
			if (due == CardColor::Yellow && runner.Yellows >= 1)
			{
				due = rules.RedCards ? CardColor::Red : (rules.BlueCards ? CardColor::Blue : CardColor::Yellow);
			}

			if (runner.Kind == Role::Keeper && due != CardColor::None)
			{
				return rules.YellowCards ? CardColor::Yellow : CardColor::None; // Nobody else can go in goal.
			}

			return due;
		}

	} // namespace

	MatchCore::MatchCore(const MatchSetup& setup) : Setup(setup), Dice(setup.Seed * 7919ull + 12345ull)
	{
		Setup.Rules = Sanitize(Setup.Rules);
		Field = MakePitch(Setup.Rules);

		for (int team = 0; team < 2; ++team)
		{
			Setup.Teams[static_cast<std::size_t>(team)] = ClampTeam(Setup.Teams[static_cast<std::size_t>(team)]);
			Sides[static_cast<std::size_t>(team)].Play = GetTeam(Setup.Teams[static_cast<std::size_t>(team)]).Play;
		}

		KickOffTeam = Dice.Below(2);
		World.Field = &Field;
		Hazards.reserve(MaxHazards);
		Fill();
		ReadWorld();
		PlaceForKickOff(KickOffTeam);

		if (!Setup.Fast)
		{
			Enter(Phase::WalkOn);
			// All over their own half, each busy with something else.
			Everyone(
				[&](Runner& runner)
				{
					const float side = Pitch::Side(runner.Team);
					const bool keeper = runner.Kind == Role::Keeper;
					const float row = static_cast<float>(runner.Slot % 3) - 1.0f;
					runner.At = keeper ? glm::vec2(-side * (Field.HalfLength - 2.0f), 0.0f)
									   : glm::vec2(-side * (3.2f + 2.5f * static_cast<float>((runner.Slot - 1) / 3) + Dice.Range(0.0f, 1.4f)), row * Field.HalfWidth * 0.42f + Dice.Range(-0.8f, 0.8f));
					runner.Spot = runner.RunTo = runner.At;
					runner.Heading = Pi * 0.5f + Dice.Range(-0.5f, 0.5f); // Towards the cameras.
					Begin(runner, Action::WarmUp, 60.0f, 0.5f, keeper ? 3 : Dice.Below(WarmUpCount));
				});
		}

		Publish();
	}

	void MatchCore::Fill()
	{
		for (int i = 0; i < MaxPlayers; ++i)
		{
			Runner& runner = R(i);
			runner = {};
			runner.Index = i;
			runner.Team = TeamOf(i);
			runner.Slot = SlotOf(i);
			runner.Withdrawn = runner.Slot >= Setup.Rules.TeamSize;
			runner.Kind = runner.Slot == 0 ? Role::Keeper : (runner.Slot == 1 ? Role::Captain : Role::Minion);
			const TeamInfo& team = GetTeam(Setup.Teams[static_cast<std::size_t>(runner.Team)]);
			runner.Stats = runner.Kind == Role::Keeper ? team.KeeperStats : (runner.Kind == Role::Captain ? team.CaptainStats : team.MinionStats);

			if (runner.Kind == Role::Minion)
			{
				// Every one of them a little different, and the same one every match.
				Rng own(static_cast<std::uint64_t>(Setup.Teams[static_cast<std::size_t>(runner.Team)] * 100 + runner.Slot));

				for (float Attributes::*what : { &Attributes::Pace, &Attributes::Agility, &Attributes::Shooting, &Attributes::Passing, &Attributes::Technique, &Attributes::Defending,
						 &Attributes::Strength, &Attributes::Stamina })
				{
					runner.Stats.*what = std::clamp(runner.Stats.*what + own.Range(-7.0f, 7.0f), 5.0f, 99.0f);
				}
			}

			runner.Heading = runner.Team == 0 ? 0.0f : Pi;
			runner.NextThought = Dice.Range(0.0f, 0.3f);
			runner.OnBench = runner.Withdrawn;
		}
	}

	void MatchCore::ReadWorld()
	{
		const float wet = std::min(1.0f, std::max(Setup.Sky.Rain, Setup.Sky.Snow * 0.8f) * Tune(Slider::WetPitch));
		World.Gravity = 9.81f * Tune(Slider::Gravity);
		World.Bounce = Tune(Slider::Bounce);
		World.Drag = Tune(Slider::AirDrag);
		World.Grip = Tune(Slider::Grip) * (1.0f + 0.9f * Setup.Sky.Snow * std::min(Tune(Slider::WetPitch), 1.5f));
		World.Swerve = Tune(Slider::Swerve);
		World.WallBounce = Tune(Slider::WallBounce);
		World.Wet = wet * (1.0f - 0.7f * Setup.Sky.Snow);
		// Gusts: slow, never the same twice, and the same in every replay of the seed.
		const float t = static_cast<float>(Tick) * TickSeconds;
		const float gust = 1.0f + 0.35f * std::sin(t * 0.41f + 1.3f) + 0.25f * std::sin(t * 1.07f);
		const float strength = Setup.Sky.Wind * Tune(Slider::WindForce) * gust;
		World.Wind = { std::cos(Setup.Sky.WindFrom) * strength, 0.0f, std::sin(Setup.Sky.WindFrom) * strength };
		Ball.Radius = BallRadius * Tune(Slider::BallSize);
	}

	void MatchCore::Tell(MatchEventKind kind, int player, int other, float value, int variant)
	{
		TellAt(kind, Ball.Position, player, other, value, variant);
	}

	void MatchCore::TellAt(MatchEventKind kind, const glm::vec3& at, int player, int other, float value, int variant, int team)
	{
		if (Events.size() > 4096)
		{
			Events.erase(Events.begin(), Events.begin() + 2048); // Nobody listens.
		}

		MatchEvent event;
		event.Kind = kind;
		event.Player = static_cast<std::int8_t>(player);
		event.Other = static_cast<std::int8_t>(other);
		event.Team = static_cast<std::int8_t>(team != -2 ? team : (player >= 0 ? TeamOf(player) : -1));
		event.Value = value;
		event.Variant = static_cast<std::uint8_t>(variant);
		event.Position = at;
		event.Clock = Clock;
		event.Tick = Tick;
		Events.push_back(event);
	}

	void MatchCore::Enter(Phase phase)
	{
		Now = phase;
		PhaseTime = 0.0f;
		GoalSeen = false;
	}

	// Two of each side run up and down, the rest stretch; then a clap, and off to their places.
	void MatchCore::WarmUp(float dt)
	{
		Everyone(
			[&](Runner& runner)
			{
				Order order;
				const bool places = PhaseTime > WalkOnPlaces - 0.6f && runner.Slot != 1;
				const bool captain = runner.Kind == Role::Captain;
				const bool shuttles = runner.Kind != Role::Keeper && !captain && runner.Slot % 3 == 0;

				if (places || PhaseTime > WalkOnPlaces)
				{
					const glm::vec2 way = SetPieceSpot(runner) - runner.At;
					const float d = Length(way);

					if (runner.Doing == Action::WarmUp)
					{
						Begin(runner, runner.Kind == Role::Keeper ? Action::KeeperReady : Action::Move, 1.0f, 0.5f);
					}

					order.Move = d > 0.3f ? Unit(way) * std::min(0.75f, d * 0.5f) : glm::vec2(0.0f);
				}
				else if (shuttles)
				{
					if (runner.Doing == Action::WarmUp)
					{
						Begin(runner, Action::Move, 1.0f, 0.5f);
					}

					// There and back, a little faster each time.
					const float turn = std::fmod(PhaseTime * 0.34f + 0.13f * static_cast<float>(runner.Slot + 2 * runner.Team), 1.0f);
					const glm::vec2 to = runner.RunTo + glm::vec2(0.0f, turn < 0.5f ? 2.6f : -2.6f);
					const glm::vec2 way = to - runner.At;
					order.Move = Length(way) > 0.35f ? Unit(way) * std::min(0.62f + 0.02f * PhaseTime, Length(way) * 0.7f) : glm::vec2(0.0f);
				}

				StepRunner(runner, order, dt);
			});
		Separate();
	}

	void MatchCore::PlaceForKickOff(int team)
	{
		++Cuts;
		Rue = Proud = -1;
		KickOffTeam = team;
		Owner = -1;
		PassFrom = PassTo = -1;
		Shooter = LastShot = -1;
		SuperShot = Burning = false;
		Heat = 0.0f;
		OffsideMarks = 0;
		Hazards.clear();
		Meter = {};
		AdvantageTeam = -1;
		Ball = {};
		Ball.Radius = BallRadius * Tune(Slider::BallSize);
		Ball.Position.y = Ball.Radius;
		DeadKind = Restart::KickOff;
		DeadTeam = team;
		DeadSpot = { 0.0f, 0.0f };
		TakerReady = false;
		DeadWait = Setup.Fast ? 0.3f : 1.4f;
		Taker = R(PlayerIndex(team, 1)).Playing() ? PlayerIndex(team, 1) : ChooseTaker(team, DeadSpot, false);

		for (Runner& runner : Runners)
		{
			if (!runner.Playing())
			{
				continue;
			}

			Begin(runner, runner.Kind == Role::Keeper ? Action::KeeperReady : Action::Move, 1.0f, 0.5f);
			runner.At = SetPieceSpot(runner);
			runner.Velocity = { 0.0f, 0.0f };
			runner.Height = runner.Rise = 0.0f;
			runner.Heading = HeadingOf(-runner.At + glm::vec2(Pitch::Side(runner.Team) * 0.01f, 0.0f));
			runner.Charge = runner.SuperHold = runner.NoTouch = 0.0f;
			runner.Upfield = runner.Rushing = runner.Reacting = false;
			runner.Intent = {};
			runner.RunLeft = 0.0f;
			runner.Slow = runner.Chill = runner.Shock = runner.Flying = runner.Ghost = 0.0f;
			runner.Stamina = std::min(1.0f, runner.Stamina + 0.35f);
		}

		if (Taker >= 0)
		{
			Runner& taker = R(Taker);
			taker.At = { -Pitch::Side(team) * 0.55f, 0.0f };
			taker.Heading = team == 0 ? 0.0f : Pi;
		}

		for (Side& side : Sides)
		{
			side.Buffered = Do::Nothing;
			side.Receiver = side.Chaser = side.Cover = -1;
			side.NextPlan = 0.0f;
		}

		Enter(Phase::KickOff);
	}

	int MatchCore::ChooseTaker(int team, const glm::vec2& spot, bool keeperToo) const
	{
		int best = -1;
		float nearest = 1.0e9f;
		Each(team,
			[&](const Runner& runner)
			{
				if (runner.Kind == Role::Keeper && !keeperToo)
				{
					return;
				}

				const float d = Dist(runner.At, spot) + (runner.Down() ? 6.0f : 0.0f) - runner.Stats.Passing * 0.03f;

				if (d < nearest)
				{
					nearest = d;
					best = runner.Index;
				}
			});
		return best;
	}

	void MatchCore::StopPlay(Restart what, int team, const glm::vec2& spot, int on, float hurt)
	{
		if (Drilling)
		{
			Dead(what, team, spot);
			return;
		}

		Owner = -1;
		PassFrom = PassTo = -1;
		Shooter = LastShot = -1;
		SuperShot = Burning = false;
		OffsideMarks = 0;
		AdvantageTeam = -1;
		DeadKind = what;
		DeadTeam = team;
		DeadSpot = spot;
		TakerReady = false;
		Taker = -1;
		StopOn = hurt > 0.56f ? on : -1;
		StopCard = CardFor;
		StopColor = CardFor >= 0 ? CardDue : CardColor::None;
		StopShown = false;
		CardFor = -1;
		CardDue = CardColor::None;
		// A card takes its time; whoever watches may cut it short (Continue).
		StopLength = StopCard >= 0 ? 3.6f : StopOn >= 0 ? 2.2f : on >= 0 ? 1.3f : Rue >= 0 || Proud >= 0 ? 2.3f : what == Restart::Corner || what == Restart::GoalKick ? 1.3f : 0.8f;
		StopLength = Setup.Fast ? std::min(StopLength, 0.12f) : StopLength;

		if (!Setup.Fast && on < 0)
		{
			// So near. And well kept.
			if (Rue >= 0 && R(Rue).Playing() && !R(Rue).Down())
			{
				Begin(R(Rue), Action::Dejected, 2.2f, 0.5f, Dice.Chance(0.6f) ? 0 : 1 + Dice.Below(RageCount - 1));
			}

			if (Proud >= 0 && R(Proud).Playing() && R(Proud).Free())
			{
				Begin(R(Proud), Action::Celebrate, 1.6f, 0.5f, 0);
			}
		}

		Rue = Proud = -1;

		for (Side& side : Sides)
		{
			side.Buffered = Do::Nothing;
			side.Receiver = -1;
		}

		Everyone(
			[](Runner& runner)
			{
				runner.Charge = runner.SuperHold = 0.0f;
				runner.RunLeft = 0.0f;

				if (runner.Doing == Action::ChargeShot || runner.Doing == Action::KeeperHold)
				{
					runner.Doing = runner.Kind == Role::Keeper ? Action::KeeperReady : Action::Move;
				}
			});
		Enter(Phase::Stoppage);
	}

	void MatchCore::StepStoppage(const std::array<PlayerInput, 2>& inputs, float dt)
	{
		// The ball goes where it was going, and is let die there.
		BallHits hits;
		StepBall(Ball, World, dt, &hits);
		const float drag = std::exp(-dt * (PhaseTime > 0.35f ? 2.2f : 0.6f));
		Ball.Velocity.x *= drag;
		Ball.Velocity.z *= drag;
		Everyone(
			[&](Runner& runner)
			{
				Order order;

				// Out of the stumble too: over with it, and not upright first.
				if (runner.Index == StopOn && PhaseTime > 0.1f && (runner.Free() || (runner.Doing == Action::Stumble && runner.Time > 0.2f)))
				{
					Begin(runner, Action::Agony, Dice.Range(1.9f, 2.4f), 0.5f, Dice.Below(AgonyCount));
					StopOn = -1;
				}

				const PlayerInput& input = inputs[static_cast<std::size_t>(runner.Team)];

				if (Sides[static_cast<std::size_t>(runner.Team)].Controlled == runner.Index && Setup.Controls[static_cast<std::size_t>(runner.Team)] == Control::Person && Length(input.Move) > 0.1f)
				{
					order.Move = input.Move * 0.8f;
				}
				else if (PhaseTime > 0.45f && runner.Index != StopCard)
				{
					// Off to where the restart wants them, without hurry.
					const glm::vec2 way = SetPieceSpot(runner) - runner.At;
					const float d = Length(way);
					order.Move = d > 0.4f ? Unit(way) * std::min(0.62f, d * 0.5f) : glm::vec2(0.0f);
				}

				StepRunner(runner, order, dt);
			});
		Separate();

		if (Now != Phase::Stoppage)
		{
			return;
		}

		if (StopCard >= 0 && !StopShown && PhaseTime > std::min(1.0f, StopLength * 0.4f))
		{
			StopShown = true;
			ShowCard(R(StopCard), StopColor);
		}

		if ((GoalSeen && (StopShown || StopCard < 0)) || PhaseTime > StopLength)
		{
			if (StopCard >= 0 && StopShown && StopColor != CardColor::Yellow)
			{
				Bench(R(StopCard));
			}

			StopCard = -1;
			Everyone(
				[&](Runner& runner)
				{
					if (runner.Doing == Action::Agony || runner.Doing == Action::Protest || runner.Doing == Action::Dejected || runner.Doing == Action::Celebrate)
					{
						Begin(runner, runner.Doing == Action::Agony ? Action::GetUp : Action::Move, 0.45f, 0.5f);
					}
				});
			Dead(DeadKind, DeadTeam, DeadSpot);
		}
	}

	void MatchCore::Dead(Restart what, int team, const glm::vec2& spot)
	{
		// Knocked back to its place where that is not far.
		const bool skipped = GoalSeen;
		const bool roll = Now == Phase::Stoppage && !skipped && what != Restart::ThrowIn && Dist(Flat(Ball.Position), spot) < 6.5f;
		// Anywhere else, or when nobody wants to watch it: the picture cuts to where it goes on.
		const bool cut = !roll && !Drilling;
		Owner = -1;
		PassFrom = PassTo = -1;
		Shooter = LastShot = -1;
		SuperShot = Burning = false;
		OffsideMarks = 0;
		AdvantageTeam = -1;
		DeadKind = what;
		DeadTeam = team;
		DeadSpot = spot;
		TakerReady = false;
		DeadWait = Setup.Fast ? Dice.Range(0.3f, 0.8f) : Dice.Range(0.9f, 1.7f);
		Taker = what == Restart::GoalKick ? PlayerIndex(team, 0) : -1;

		if (what == Restart::Penalty)
		{
			// The best shot of those who can still stand.
			float best = -1.0f;
			Each(team,
				[&](const Runner& runner)
				{
					if (runner.Kind != Role::Keeper && runner.Stats.Shooting > best)
					{
						best = runner.Stats.Shooting;
						Taker = runner.Index;
					}
				});
		}

		if (Taker < 0 || !R(Taker).Playing())
		{
			Taker = ChooseTaker(team, spot, false);
		}

		Ball.Velocity = Ball.Spin = glm::vec3(0.0f);
		Ball.Position = roll ? Ball.Position : Ground(spot, Ball.Radius);
		Stats[static_cast<std::size_t>(team)].Corners += what == Restart::Corner ? 1 : 0;
		TellAt(MatchEventKind::SetPiece, Ball.Position, Taker, -1, cut ? 1.0f : 0.0f, static_cast<int>(what), team);

		for (Side& side : Sides)
		{
			side.Buffered = Do::Nothing;
			side.Receiver = -1;
		}

		Everyone(
			[](Runner& runner)
			{
				runner.Charge = runner.SuperHold = 0.0f;
				runner.RunLeft = 0.0f;

				if (runner.Doing == Action::ChargeShot || runner.Doing == Action::KeeperHold)
				{
					runner.Doing = runner.Kind == Role::Keeper ? Action::KeeperReady : Action::Move;
				}
			});
		Enter(Phase::SetPiece);

		if (cut)
		{
			++Cuts;
			// Everybody is nearly there, and walks the last of it into place.
			Everyone(
				[&](Runner& runner)
				{
					const glm::vec2 stand = SetPieceSpot(runner);
					const glm::vec2 way = runner.At - stand;
					const float d = Length(way);
					const float most = runner.Index == Taker ? 1.1f : (skipped ? 0.4f : 2.4f);

					if (d <= most)
					{
						return;
					}

					runner.At = stand + way / d * most;
					runner.Heading = HeadingOf(-way);
					runner.Velocity = -way / d * 1.4f;

					if (runner.Height <= 0.0f && runner.Doing != Action::Move && runner.Doing != Action::KeeperReady)
					{
						Begin(runner, runner.Kind == Role::Keeper ? Action::KeeperReady : Action::Move, 1.0f, 0.5f);
					}
				});
			DeadWait *= skipped ? 0.45f : 1.0f;
		}
	}

	glm::vec2 MatchCore::SetPieceSpot(const Runner& runner) const
	{
		const float side = Pitch::Side(runner.Team);
		const float home = -side * Field.HalfLength;
		const bool ours = runner.Team == DeadTeam;

		if (runner.Index == Taker)
		{
			// Behind the ball, the way it is to go.
			glm::vec2 way(side, 0.0f);

			if (DeadKind == Restart::Corner || DeadKind == Restart::ThrowIn || DeadKind == Restart::KickIn)
			{
				way = Unit(glm::vec2(DeadSpot.x * (DeadKind == Restart::Corner ? 0.75f : 1.0f), 0.0f) - DeadSpot, { side, 0.0f });
			}

			return DeadSpot - way * 0.5f;
		}

		if (runner.Kind == Role::Keeper && !runner.Upfield)
		{
			return { home + side * (DeadKind == Restart::Penalty && !ours ? 0.1f : 0.9f), 0.0f };
		}

		glm::vec2 spot = FormationSpot(runner);
		const int outfield = std::max(1, Setup.Rules.TeamSize - 1);
		const int place = runner.Slot - 1;

		if (DeadKind == Restart::KickOff)
		{
			// Everybody in their own half.
			spot.x = side * std::min(side * spot.x, -1.2f - 0.02f * std::abs(spot.y));

			if (!ours && Length(spot) < Field.CircleRadius + 0.3f)
			{
				spot = Unit(spot, { -side, 0.0f }) * (Field.CircleRadius + 0.5f);
				spot.x = side * std::min(side * spot.x, -0.5f);
			}
		}
		else if (DeadKind == Restart::Penalty)
		{
			// Round the edge of the box, out of it.
			const float goal = Field.AttackX(DeadTeam);
			const float edge = goal - Pitch::Side(DeadTeam) * (std::max(Field.BoxLength, Field.SpotDistance + 1.5f) + 1.2f);
			const float step = Field.HalfWidth * 1.4f / static_cast<float>(outfield + 1);
			return { edge - Pitch::Side(DeadTeam) * (ours ? 0.0f : 1.0f), -Field.HalfWidth * 0.7f + step * (static_cast<float>(place) + (ours ? 0.7f : 1.2f)) };
		}
		else if (DeadKind == Restart::Corner || (DeadKind == Restart::FreeKick && std::abs(DeadSpot.x - Field.AttackX(DeadTeam)) < Field.HalfLength * 0.6f))
		{
			const float goal = Field.AttackX(DeadTeam);
			const float in = -Pitch::Side(DeadTeam);
			const float far = DeadSpot.y > 0.0f ? -1.0f : 1.0f;
			// Near post, far post, spot, edge; one stays back.
			constexpr float depth[] = { 7.5f, 2.4f, 3.4f, 4.6f, 8.0f, 3.0f, 5.5f, 9.5f, 12.0f, 14.0f };
			constexpr float across[] = { 0.1f, -0.9f, 1.1f, 0.2f, -0.5f, 0.6f, -1.6f, 1.7f, 0.0f, 0.9f };
			const std::size_t i = static_cast<std::size_t>(std::clamp(runner.Kind == Role::Keeper ? 3 : place, 0, 9));

			if (ours && place == outfield - 1 && outfield > 2 && runner.Kind != Role::Keeper)
			{
				return { DeadSpot.x * 0.15f, 0.0f };
			}

			spot = { goal + in * depth[i] * (ours ? 1.0f : 0.8f), far * across[i] * Field.GoalHalfWidth * 1.2f };
		}

		if (!ours)
		{
			// Ten yards, in a small way.
			const float room = DeadKind == Restart::Penalty ? 5.0f : KeepAway;

			if (const glm::vec2 away = spot - DeadSpot; Length(away) < room)
			{
				spot = DeadSpot + Unit(away, { -side, 0.0f }) * room;
			}
		}
		else if ((DeadKind == Restart::KickIn || DeadKind == Restart::ThrowIn) && place < outfield)
		{
			// Come and show for it.
			spot = glm::mix(spot, DeadSpot * glm::vec2(1.0f, 0.55f), 0.35f);
		}

		const float inX = Field.HalfLength - 0.6f;
		const float inZ = Field.HalfWidth - 0.6f;
		return glm::clamp(spot, glm::vec2(-inX, -inZ), glm::vec2(inX, inZ));
	}

	void MatchCore::StepSetPiece(float dt)
	{
		if (Taker < 0 || !R(Taker).Playing())
		{
			Taker = ChooseTaker(DeadTeam, DeadSpot, true);

			if (Taker < 0)
			{
				return;
			}
		}

		Runner& taker = R(Taker);
		const bool throwing = DeadKind == Restart::ThrowIn;

		if (!throwing && !TakerReady)
		{
			const glm::vec3 place = Ground(DeadSpot, Ball.Radius);
			const glm::vec3 next = glm::mix(Ball.Position, place, 1.0f - std::exp(-dt * 5.0f));
			Ball.Velocity = glm::distance(Ball.Position, place) > 0.02f ? (next - Ball.Position) / dt : glm::vec3(0.0f);
			Ball.Position = glm::distance(next, place) > 0.02f ? next : place;
		}

		const glm::vec2 stand = SetPieceSpot(taker);

		if (!TakerReady && taker.Free() && (Dist(taker.At, stand) < 0.35f || PhaseTime > 6.0f))
		{
			TakerReady = true;
			Ball.Position = Ground(DeadSpot, Ball.Radius);
			Ball.Velocity = glm::vec3(0.0f);
			taker.At = stand;
			taker.Velocity = { 0.0f, 0.0f };
			taker.Heading = HeadingOf(DeadSpot - stand);
			Begin(taker, throwing ? Action::ThrowInHold : Action::SetPieceWait, 1.0f, 0.5f);
			BoxTime = 0.0f;
		}

		if (throwing && TakerReady)
		{
			Ball.Position = Ground(taker.At + HeadingVector(taker.Heading) * 0.05f, 2.05f);
		}

		if (!TakerReady)
		{
			return;
		}

		BoxTime += dt;

		const bool person = Setup.Controls[static_cast<std::size_t>(DeadTeam)] == Control::Person;

		if (person && BoxTime < 8.0f)
		{
			return; // ReadPerson takes it.
		}

		if (BoxTime < DeadWait)
		{
			return;
		}

		// The computer's choice.
		const glm::vec2 goal(Field.AttackX(DeadTeam), 0.0f);

		if (DeadKind == Restart::Penalty)
		{
			PickShot(taker, taker.ShotAim, taker.ShotHeight);
			TakeSetPiece(Do::Shoot, -1, { goal.x, taker.ShotAim }, Dice.Range(0.35f, 0.7f));
			return;
		}

		if (DeadKind == Restart::FreeKick && Dist(DeadSpot, goal) < 24.0f && ShotOdds(taker, DeadSpot, false) > 0.05f && Dice.Chance(0.7f))
		{
			PickShot(taker, taker.ShotAim, taker.ShotHeight);
			TakeSetPiece(Do::Finesse, -1, { goal.x, taker.ShotAim }, Dice.Range(0.5f, 0.75f));
			return;
		}

		int best = -1;
		float worth = -1.0f;
		Do how = Do::Pass;
		Each(DeadTeam,
			[&](const Runner& mate)
			{
				if (mate.Index == Taker || (mate.Kind == Role::Keeper && !mate.Upfield))
				{
					return;
				}

				const float d = Dist(mate.At, DeadSpot);
				const float ground = d < (throwing ? 9.0f : 18.0f) ? PassOdds(taker, mate.At, mate.Index, 12.0f, false) : 0.1f;
				const float air = d > 6.0f && d < (throwing ? 14.0f : 40.0f) ? PassOdds(taker, mate.At, mate.Index, 14.0f, true) : 0.0f;
				const float threat = 0.12f + Threat(DeadTeam, mate.At) * (DeadKind == Restart::Corner ? 3.0f : 1.0f);
				const float g = ground * threat * Dice.Range(0.8f, 1.2f);
				const float a = air * threat * Dice.Range(0.8f, 1.2f) * (DeadKind == Restart::Corner ? 1.5f : 0.8f);

				if (std::max(g, a) > worth)
				{
					worth = std::max(g, a);
					best = mate.Index;
					how = a > g ? Do::Lob : Do::Pass;
				}
			});

		if (best >= 0)
		{
			TakeSetPiece(how, best, R(best).At, 0.5f);
		}
		else
		{
			TakeSetPiece(Do::Lob, -1, DeadSpot * 0.3f, 0.6f);
		}
	}

	void MatchCore::TakeSetPiece(Do what, int target, const glm::vec2& aim, float power)
	{
		Order order;
		order.What = what;
		order.Target = target;
		order.Aim = aim;
		order.Power = power;
		TakeSetPiece(order);
	}

	void MatchCore::TakeSetPiece(const Order& given)
	{
		Runner& taker = R(Taker);
		const Restart kind = DeadKind;
		Order order = given;
		order.Height = taker.ShotHeight;
		Owner = Taker;
		taker.Heading = HeadingOf(order.Aim - DeadSpot);
		taker.Doing = Action::Move;
		LastTouch = Taker;
		LastTeam = DeadTeam;
		PlanKick(taker, order, false);

		if (kind == Restart::ThrowIn)
		{
			Begin(taker, Action::ThrowIn, 0.55f, 0.55f);
		}

		if (kind == Restart::KickOff)
		{
			TellAt(MatchEventKind::KickOff, Ball.Position, Taker, -1, 0.0f, 0, DeadTeam);
			Tell(MatchEventKind::Whistle, -1, -1, 0.0f);
		}

		DeadKind = kind == Restart::ThrowIn ? Restart::ThrowIn : Restart::None;
		Enter(Phase::Play);
	}

	void MatchCore::WatchLines()
	{
		if (Field.Walls || Owner >= 0)
		{
			if (Field.Walls || R(Owner).Doing == Action::ThrowIn)
			{
				return;
			}
		}

		const glm::vec2 at = Flat(Ball.Position);
		const float r = Ball.Radius;
		const bool side = std::abs(at.y) > Field.HalfWidth + r;
		const bool end = std::abs(at.x) > Field.HalfLength + r;

		if ((!side && !end) || GoalAt(Ball, Field) >= 0)
		{
			return;
		}

		const int other = 1 - LastTeam;
		TellAt(MatchEventKind::OutOfPlay, Ball.Position);

		if (end)
		{
			const int defending = at.x > 0.0f ? 1 : 0;
			const float x = at.x > 0.0f ? 1.0f : -1.0f;
			const float z = at.y > 0.0f ? 1.0f : -1.0f;

			if (Shooter >= 0 && ShotAge < 2.5f && std::abs(at.y) < Field.GoalHalfWidth + 2.0f && Ball.Position.y < Field.GoalHeight + 1.8f && LastTeam != defending)
			{
				TellAt(MatchEventKind::NearMiss, Ball.Position, Shooter, -1, ShotChance);
				Rue = Shooter;
			}

			if (LastTeam == defending)
			{
				Proud = LastTouch >= 0 && R(LastTouch).Kind == Role::Keeper && ShotAge < 2.5f ? LastTouch : -1;
				StopPlay(Restart::Corner, 1 - defending, { x * (Field.HalfLength - 0.2f), z * (Field.HalfWidth - 0.2f) });
			}
			else
			{
				StopPlay(Restart::GoalKick, defending, { x * (Field.HalfLength - std::min(3.0f, Field.BoxLength * 0.6f)), z * Field.GoalHalfWidth * 0.8f });
			}
		}
		else
		{
			StopPlay(Setup.Rules.Lines == OutOfPlay::ThrowIn ? Restart::ThrowIn : Restart::KickIn, other,
				{ std::clamp(at.x, -Field.HalfLength + 0.5f, Field.HalfLength - 0.5f), at.y > 0.0f ? Field.HalfWidth : -Field.HalfWidth });
		}
	}

	void MatchCore::ScoreGoal(int team)
	{
		// What the keeper spills over the line is still the goal of whoever shot.
		if (Shooter < 0 && LastShot >= 0 && TeamOf(LastShot) == team && ShotAge < 2.5f && LastTouch >= 0 && TeamOf(LastTouch) != team && SlotOf(LastTouch) == 0)
		{
			Shooter = LastShot;
		}

		const bool own = LastTouch >= 0 && TeamOf(LastTouch) != team && (Shooter < 0 || TeamOf(Shooter) != team);
		int scorer = Shooter >= 0 && TeamOf(Shooter) == team ? Shooter : LastTouch;
		GoalRecord goal;
		goal.Team = team;
		goal.Own = own;
		goal.Player = scorer;
		goal.Assist = !own && AssistTo == scorer && AssistFrom >= 0 && TeamOf(AssistFrom) == team && AssistAge < 12.0f ? AssistFrom : -1;
		goal.Super = SuperShot;
		goal.Worth = SuperShot ? Setup.Rules.SuperGoals : 1;
		goal.Clock = Clock;
		goal.Minute = MinuteNow();
		Goals.push_back(goal);
		Score[static_cast<std::size_t>(team)] += goal.Worth;
		Stats[static_cast<std::size_t>(team)].Goals += goal.Worth;

		if (!own && scorer >= 0)
		{
			Numbers[static_cast<std::size_t>(scorer)].Goals += goal.Worth;

			if (!ShotCounted && Shooter == scorer)
			{
				++Stats[static_cast<std::size_t>(team)].OnTarget;
			}

			if (goal.Assist >= 0)
			{
				++Numbers[static_cast<std::size_t>(goal.Assist)].Assists;
			}
		}

		TellAt(own ? MatchEventKind::OwnGoal : MatchEventKind::Goal, Ball.Position, scorer, goal.Assist, static_cast<float>(goal.Worth), SuperShot ? 1 : 0, team);
		Tell(MatchEventKind::Whistle, -1, -1, 1.0f);
		KickOffTeam = 1 - team;
		Rate();
		Owner = -1;
		Shooter = LastShot = -1;
		AddHype(1 - team, 0.12f); // The crowd likes a fight back.

		Everyone(
			[&](Runner& runner)
			{
				runner.Charge = runner.SuperHold = 0.0f;

				if (runner.Down() || runner.Doing == Action::SlideTackle || runner.Doing == Action::KeeperDive)
				{
					return;
				}

				if (runner.Team == team)
				{
					Begin(runner, Action::Celebrate, 60.0f, 0.5f, Dice.Below(CelebrationCount));
				}
				else
				{
					Begin(runner, runner.Kind == Role::Keeper ? Action::KeeperBeaten : Action::Dejected, 60.0f, 0.5f, Dice.Chance(0.35f) ? 0 : Dice.Below(RageCount));
				}
			});
		Enter(Phase::Goal);
	}

	void MatchCore::RunClock(float dt)
	{
		if (Drilling)
		{
			return;
		}

		if (Now != Phase::Play && !(Now == Phase::SetPiece && !Setup.Rules.LiveClock))
		{
			return;
		}

		Clock += dt;
		HalfClock += dt;

		if (Half >= 3)
		{
			return;
		}

		const float left = HalfSeconds() - HalfClock;
		const bool last = Half == 2 || !Setup.Rules.Halves;

		for (const float mark : { 30.0f, 10.0f, 5.0f, 4.0f, 3.0f, 2.0f, 1.0f })
		{
			if (last && left <= mark && Warned > mark)
			{
				Tell(MatchEventKind::ClockWarning, -1, -1, mark);
				Warned = mark;
				break;
			}
		}

		if (left > 0.0f)
		{
			return;
		}

		// An attack is played out, but not for ever.
		const bool danger = Now == Phase::Play && ((Shooter >= 0 && ShotAge < 1.5f) || (Owner >= 0 && Pitch::Side(TeamOf(Owner)) * R(Owner).At.x > Field.HalfLength * 0.45f));
		Added = -left;

		if ((danger && Added < 6.0f) || (Now == Phase::SetPiece && DeadKind == Restart::Penalty))
		{
			return;
		}

		EndHalf();
	}

	void MatchCore::EndHalf()
	{
		Added = 0.0f;
		Tell(MatchEventKind::Whistle, -1, -1, 1.0f);

		if (Half == 1 && Setup.Rules.Halves)
		{
			Tell(MatchEventKind::HalfTime);
			Enter(Phase::HalfTime);
			return;
		}

		if (Score[0] == Score[1] && (Setup.Knockout || Setup.Rules.Tie == TieBreak::SuddenDeath))
		{
			Tell(MatchEventKind::SuddenDeath);
			Enter(Phase::SuddenDeathBreak);
			return;
		}

		Finish();
	}

	void MatchCore::BeginSuddenDeath()
	{
		Half = 3;
		HalfClock = 0.0f;
		ThinTime = 0.0f;
		SuddenTime = 0.0f;
		KickOffTeam = Dice.Below(2);

		Everyone([](Runner& runner) { runner.Stamina = std::min(1.0f, runner.Stamina + 0.5f); });
	}

	void MatchCore::Finish()
	{
		Finished = true;
		WinnerSide = Score[0] == Score[1] ? -1 : (Score[0] > Score[1] ? 0 : 1);
		Tell(MatchEventKind::Whistle, -1, -1, 2.0f);
		TellAt(MatchEventKind::FullTime, Ball.Position, -1, -1, 0.0f, 0, WinnerSide);
		Rate();
		Hazards.clear();

		Everyone(
			[&](Runner& runner)
			{
				if (!runner.Down())
				{
					const bool won = runner.Team == WinnerSide;
					Begin(runner, won ? Action::Celebrate : (WinnerSide < 0 ? Action::Move : Action::Dejected), 600.0f, 0.5f, Dice.Below(won ? CelebrationCount : RageCount));
				}
			});
		Owner = -1;
		Enter(Phase::FullTime);
	}

	void MatchCore::Foul(Runner& by, Runner& on, float severity, bool offTheBall)
	{
		if (Setup.Rules.Lawless || Now != Phase::Play || by.Team == on.Team)
		{
			return;
		}

		severity += offTheBall ? 0.18f : 0.0f;

		if (severity * Tune(Slider::RefStrictness) < 0.34f || !Dice.Chance(Setup.Tune.Get(Slider::RefEyesight) * 0.01f))
		{
			return;
		}

		++Stats[static_cast<std::size_t>(by.Team)].Fouls;
		TellAt(MatchEventKind::Foul, Ground(on.At), by.Index, on.Index, severity);
		const MatchRules& rules = Setup.Rules;
		const float anger = severity * Tune(Slider::CardHaste) * Dice.Range(0.85f, 1.15f);
		CardColor due = CardColor::None;

		if (anger > 1.20f && rules.RedCards)
		{
			due = CardColor::Red;
		}
		else if (anger > 0.94f && rules.BlueCards)
		{
			due = CardColor::Blue;
		}
		else if (anger > 0.76f)
		{
			due = rules.YellowCards ? CardColor::Yellow : (rules.BlueCards && anger > 0.82f ? CardColor::Blue : CardColor::None);
		}

		due = Next(due, by, rules);

		if (due == CardColor::Red)
		{
			int left = 0;
			Each(by.Team, [&](const Runner&) { ++left; });

			if (left <= 3)
			{
				due = rules.BlueCards ? CardColor::Blue : CardColor::None; // Somebody has to play.
			}
		}

		const float own = Field.AttackX(on.Team);
		const bool box = std::abs(on.At.x - own) < Field.BoxLength && std::abs(on.At.y) < Field.BoxHalfWidth;

		if (due != CardColor::None && (CardFor < 0 || due > CardDue))
		{
			CardFor = by.Index;
			CardDue = due;
		}

		const bool playing = Owner >= 0 && TeamOf(Owner) == on.Team && Owner != on.Index;

		if (rules.Advantage && playing && !box && due != CardColor::Red)
		{
			AdvantageTeam = on.Team;
			AdvantageLeft = 2.4f;
			AdvantageSpot = on.At;
			TellAt(MatchEventKind::Advantage, Ground(on.At), on.Index);
			return;
		}

		Tell(MatchEventKind::Whistle, -1, -1, 0.0f);

		if (box)
		{
			StopPlay(Restart::Penalty, on.Team, { own - Pitch::Side(on.Team) * Field.SpotDistance, 0.0f }, on.Index, severity);
		}
		else
		{
			const glm::vec2 most(Field.HalfLength - 0.8f, Field.HalfWidth - 0.8f);
			StopPlay(Restart::FreeKick, on.Team, glm::clamp(on.At, -most, most), on.Index, severity);
		}
	}

	void MatchCore::ShowCard(Runner& runner, CardColor color)
	{
		TeamStats& stats = Stats[static_cast<std::size_t>(runner.Team)];
		TellAt(MatchEventKind::Card, Ground(runner.At), runner.Index, -1, 0.0f, static_cast<int>(color));

		switch (color)
		{
		case CardColor::Yellow:
			++runner.Yellows;
			++stats.Yellows;
			break;
		case CardColor::Blue:
			++stats.Blues;
			break;
		case CardColor::Red:
			++stats.Reds;
			break;
		default:
			break;
		}

		if (!runner.Down() || runner.Doing == Action::GetUp)
		{
			Begin(runner, Action::Protest, Now == Phase::Stoppage ? 6.0f : 1.9f, 0.5f, Dice.Below(ProtestCount));
		}

		if (Now != Phase::Stoppage && color != CardColor::Yellow)
		{
			StopColor = color;
			Bench(runner);
		}
	}

	// Off with them, for good or for a while, by the card they saw.
	void MatchCore::Bench(Runner& runner)
	{
		runner.OnBench = true;
		runner.SentOff = runner.SentOff || StopColor == CardColor::Red;
		runner.Bin = StopColor == CardColor::Blue ? SinBinSeconds * Tune(Slider::SinBinTime) : runner.Bin;
		Begin(runner, Action::Off, 1.0f, 0.5f);

		if (Owner == runner.Index)
		{
			Owner = -1;
		}

		if (Taker == runner.Index)
		{
			Taker = -1;
		}

		if (Side& side = Sides[static_cast<std::size_t>(runner.Team)]; side.Controlled == runner.Index)
		{
			side.Controlled = -1;
		}
	}

	void MatchCore::StepReferee(float dt)
	{
		for (Runner& runner : Runners)
		{
			if (runner.Bin > 0.0f && Now == Phase::Play)
			{
				runner.Bin -= dt;

				if (runner.Bin <= 0.0f && !runner.SentOff && !runner.Withdrawn)
				{
					runner.Bin = 0.0f;
					runner.OnBench = false;
					runner.At = { -Pitch::Side(runner.Team) * 2.0f, -Field.HalfWidth + 0.8f };
					runner.Velocity = { 0.0f, 0.0f };
					Begin(runner, Action::Move, 1.0f, 0.5f);
					TellAt(MatchEventKind::SinBinOver, Ground(runner.At), runner.Index);
				}
			}
		}

		if (AdvantageTeam >= 0)
		{
			AdvantageLeft -= dt;

			if (Owner >= 0 && TeamOf(Owner) != AdvantageTeam && AdvantageLeft > 0.6f)
			{
				// It came to nothing: back to where it was.
				const int team = AdvantageTeam;
				Tell(MatchEventKind::Whistle, -1, -1, 0.0f);
				StopPlay(Restart::FreeKick, team, glm::clamp(AdvantageSpot, glm::vec2(-Field.HalfLength + 0.8f, -Field.HalfWidth + 0.8f), glm::vec2(Field.HalfLength - 0.8f, Field.HalfWidth - 0.8f)));
			}
			else if (AdvantageLeft <= 0.0f)
			{
				AdvantageTeam = -1;
			}
		}

		if (CardFor >= 0 && AdvantageTeam < 0 && Now != Phase::Play && Now != Phase::Stoppage)
		{
			ShowCard(R(CardFor), CardDue);
			CardFor = -1;
			CardDue = CardColor::None;
		}
	}

	float MatchCore::MinuteNow() const
	{
		const float per = Setup.Rules.Halves ? 45.0f : 90.0f;

		if (Half == 3)
		{
			return 90.0f + HalfClock / 12.0f;
		}

		return (Half == 2 ? 45.0f : 0.0f) + std::min(HalfClock / HalfSeconds(), 1.0f) * per;
	}

	void MatchCore::Rate()
	{
		for (int i = 0; i < MaxPlayers; ++i)
		{
			const PlayerStats& n = Numbers[static_cast<std::size_t>(i)];
			const int conceded = Score[static_cast<std::size_t>(1 - TeamOf(i))];
			const int scored = Score[static_cast<std::size_t>(TeamOf(i))];
			float rating = 6.0f + 1.0f * static_cast<float>(n.Goals) + 0.6f * static_cast<float>(n.Assists) + 0.18f * static_cast<float>(n.Tackles) + 0.12f * static_cast<float>(n.Skills)
				+ 0.05f * static_cast<float>(n.BigHits) + 0.3f * static_cast<float>(n.Saves);
			rating += n.Passes > 3 ? 1.2f * (static_cast<float>(n.PassesDone) / static_cast<float>(n.Passes) - 0.7f) : 0.0f;
			rating += scored > conceded ? 0.4f : (scored < conceded ? -0.4f : 0.0f);
			rating -= SlotOf(i) == 0 ? 0.35f * static_cast<float>(conceded) : 0.0f;
			Numbers[static_cast<std::size_t>(i)].Rating = std::clamp(rating, 3.0f, 10.0f);
		}
	}

	void MatchCore::Step(const std::array<PlayerInput, 2>& inputs)
	{
		++Tick;
		ReadWorld();
		const float dt = TickSeconds * Tune(Slider::GameSpeed);
		PhaseTime += TickSeconds;

		switch (Now)
		{
		case Phase::WalkOn:
			WarmUp(dt);

			if (PhaseTime > WalkOnSeconds)
			{
				PlaceForKickOff(KickOffTeam);
			}

			break;
		case Phase::KickOff:
		case Phase::SetPiece:
		case Phase::Play:
		{
			for (int team = 0; team < 2; ++team)
			{
				PlanTeam(team, dt);

				if (Setup.Controls[static_cast<std::size_t>(team)] == Control::Person)
				{
					ChooseControlled(team, inputs[static_cast<std::size_t>(team)], dt);
				}
				else
				{
					Sides[static_cast<std::size_t>(team)].Controlled = -1;
				}
			}

			if (Now != Phase::Play)
			{
				StepSetPiece(dt);
			}

			// The two sides take turns to go first: nobody wins every coin toss.
			for (int n = 0; n < Setup.Rules.TeamSize * 2; ++n)
			{
				const int team = (n + static_cast<int>(Tick)) & 1;
				Runner& runner = R(PlayerIndex(team, n / 2));

				if (!runner.Playing())
				{
					continue;
				}

				Order order;

				if (Sides[static_cast<std::size_t>(team)].Controlled == runner.Index)
				{
					order = ReadPerson(team, inputs[static_cast<std::size_t>(team)], dt);
				}
				else if (Now != Phase::Play)
				{
					if (runner.Index != Taker || !TakerReady)
					{
						const glm::vec2 way = SetPieceSpot(runner) - runner.At;
						const float d = Length(way);
						order.Move = d > 0.25f ? Unit(way) * std::min(1.0f, d * 0.8f) : glm::vec2(0.0f);
						order.Sprint = d > 5.0f;
					}
				}
				else
				{
					order = Think(runner, dt);
				}

				StepRunner(runner, order, dt);

				if (Now == Phase::SuperMoment || Now == Phase::Goal)
				{
					break;
				}
			}

			Separate();

			if (Now == Phase::Play)
			{
				StepBallInPlay(dt);
				StepShow(dt);
			}

			if (Now == Phase::Play)
			{
				WatchLines();
			}

			StepReferee(dt);
			RunClock(TickSeconds);

			if (Half == 3 && Now == Phase::Play)
			{
				SuddenTime += TickSeconds;
				ThinTime += TickSeconds;

				if (ThinTime > SuddenThin)
				{
					// The pitch empties until somebody has the room to win it.
					ThinTime = 0.0f;

					for (int team = 0; team < 2; ++team)
					{
						for (int slot = Setup.Rules.TeamSize - 1; slot > 2; --slot)
						{
							Runner& runner = R(PlayerIndex(team, slot));

							if (runner.Playing() && Owner != runner.Index)
							{
								runner.Withdrawn = runner.OnBench = true;
								Begin(runner, Action::Off, 1.0f, 0.5f);

								if (Sides[static_cast<std::size_t>(team)].Controlled == runner.Index)
								{
									Sides[static_cast<std::size_t>(team)].Controlled = -1;
								}

								break;
							}
						}
					}
				}
			}

			break;
		}
		case Phase::Stoppage:
			StepStoppage(inputs, dt);
			break;
		case Phase::SuperMoment:
			StepSuper(TickSeconds, inputs);
			break;
		case Phase::Goal:
		{
			// The ball settles in the net; the scorer's friends come running.
			BallHits hits;
			StepBall(Ball, World, dt, &hits);

			for (int i = 0; i < hits.Count; ++i)
			{
				if (const BallHit& hit = hits.List[static_cast<std::size_t>(i)]; hit.What == BallContact::GoalNet && hit.Speed > 0.8f)
				{
					TellAt(MatchEventKind::NetHit, hit.Position, -1, -1, hit.Speed);
				}
			}

			const int scorer = Goals.empty() ? -1 : Goals.back().Player;
			Everyone(
				[&](Runner& runner)
				{
					Order order;

					if (runner.Doing == Action::Celebrate && scorer >= 0 && TeamOf(scorer) == runner.Team && runner.Kind != Role::Keeper)
					{
						const glm::vec2 corner(Field.AttackX(runner.Team) * 0.72f, Field.HalfWidth * 0.62f);
						const glm::vec2 to = runner.Index == scorer ? corner : R(scorer).At + HeadingVector(static_cast<float>(runner.Slot) * 1.7f) * 1.5f;
						const glm::vec2 way = to - runner.At;
						order.Move = PhaseTime > 0.3f && PhaseTime < 4.5f && Length(way) > 0.4f ? Unit(way) * std::min(1.0f, Length(way) * 0.5f) : glm::vec2(0.0f);
					}

					StepRunner(runner, order, dt);
				});
			Separate();

			if (!Drilling && (GoalSeen || PhaseTime > (Setup.Fast ? 0.6f : LongestGoal)))
			{
				const int limit = Setup.Rules.GoalLimit;

				if (Half == 3 || (limit > 0 && std::max(Score[0], Score[1]) >= limit))
				{
					Finish();
				}
				else
				{
					PlaceForKickOff(KickOffTeam);
				}
			}

			break;
		}
		case Phase::HalfTime:
			if (GoalSeen || PhaseTime > (Setup.Fast ? 0.1f : 6.0f))
			{
				Half = 2;
				HalfClock = 0.0f;
				Everyone([](Runner& runner) { runner.Stamina = 1.0f; });
				PlaceForKickOff(1 - KickOffTeam);
			}

			break;
		case Phase::SuddenDeathBreak:
			if (PhaseTime > (Setup.Fast ? 0.1f : 4.0f))
			{
				BeginSuddenDeath();
				PlaceForKickOff(KickOffTeam);
			}

			break;
		case Phase::FullTime:
			StepBall(Ball, World, dt);
			Everyone([&](Runner& runner) { StepRunner(runner, {}, dt); });
			break;
		}

		Publish();
	}

	void MatchCore::Publish()
	{
		MatchSnapshot& s = Shown;
		s.Tick = Tick;
		s.Now = Now;
		s.Dead = Now == Phase::KickOff || Now == Phase::SetPiece ? DeadKind : Restart::None;
		s.DeadTeam = static_cast<std::int8_t>(s.Dead != Restart::None ? DeadTeam : -1);
		s.Half = static_cast<std::uint8_t>(Half);
		s.PlayersPerTeam = static_cast<std::uint8_t>(Setup.Rules.TeamSize);
		s.PhaseTime = PhaseTime;
		s.Clock = Clock;
		s.ClockLeft = Half == 3 ? HalfClock : std::max(0.0f, HalfSeconds() - HalfClock);
		s.Added = Added;
		s.Advantage = static_cast<std::int8_t>(AdvantageTeam);
		s.Wind = World.Wind;

		for (int team = 0; team < 2; ++team)
		{
			const Side& side = Sides[static_cast<std::size_t>(team)];
			TeamView& view = s.Teams[static_cast<std::size_t>(team)];
			view.Score = static_cast<std::uint8_t>(std::min(Score[static_cast<std::size_t>(team)], 255));
			view.Hype = side.Hype;
			view.Ability = side.Ability;
			view.Powers = side.Powers;
		}

		for (int i = 0; i < MaxPlayers; ++i)
		{
			const Runner& runner = R(i);
			PlayerView& view = s.Players[static_cast<std::size_t>(i)];
			const Side& side = Sides[static_cast<std::size_t>(runner.Team)];
			view.Active = runner.Playing();
			view.Kind = runner.Kind;

			if (runner.OnBench)
			{
				// In front of the bench, on the far side.
				view.Position = { -Pitch::Side(runner.Team) * (3.0f + 1.1f * static_cast<float>(runner.Slot)), 0.0f, -Field.HalfWidth - 1.4f };
				view.Heading = Pi * 0.5f;
				view.Velocity = { 0.0f, 0.0f };
				view.Doing = Action::Off;
				view.HasBall = view.Controlled = false;
				view.MarkedReceiver = 0;
				view.Effects = 0;
				continue;
			}

			view.Position = Ground(runner.At, runner.Height);
			view.Velocity = runner.Velocity;
			view.Heading = runner.Heading;
			view.Doing = runner.Doing;
			view.Variant = runner.Variant;
			view.Yellows = static_cast<std::uint8_t>(runner.Yellows);
			view.ActionTime = runner.Time;
			view.ActionLength = runner.Length;
			view.Contact = runner.Contact;
			view.Lean = runner.Lean;
			view.Stamina = runner.Stamina;
			view.Charge = runner.Charge;
			view.TouchAge = Owner == i ? runner.TouchWait : 10.0f;
			view.Balance = std::clamp(runner.Balance, 0.0f, 1.0f);
			view.RightFoot = runner.RightFoot;
			view.Blow = runner.Blow;
			view.BlowAge = std::min(runner.BlowAge, 10.0f);
			view.BlowPart = static_cast<std::uint8_t>(runner.BlowPart);
			view.HasBall = Owner == i;
			view.Controlled = side.Controlled == i;
			view.MarkedReceiver = static_cast<std::int8_t>(side.Controlled >= 0 && side.Receiver == i && side.ReceiverLeft > 0.0f ? 1 : 0);
			std::uint16_t effects = 0;
			effects |= runner.Nitro > 0.0f ? EffectNitro : 0;
			effects |= runner.Iron > 0.0f ? EffectIron : 0;
			effects |= runner.Slow > 0.0f ? EffectSlow : 0;
			effects |= runner.Chill > 0.0f ? EffectChill : 0;
			effects |= runner.HotFoot > 0.0f ? EffectHotFoot : 0;
			effects |= runner.Flying > 0.0f ? EffectFlying : 0;
			effects |= runner.Ghost > 0.0f ? EffectGhost : 0;
			effects |= runner.Magnet > 0.0f ? EffectMagnet : 0;
			effects |= runner.Shock > 0.0f ? EffectShock : 0;
			effects |= Numbers[static_cast<std::size_t>(i)].Goals >= 2 ? EffectOnFire : 0;
			view.Effects = effects;
		}

		s.Ball.Position = Ball.Position;
		s.Ball.Velocity = Ball.Velocity;
		s.Ball.Spin = Ball.Spin;
		s.Ball.Heat = Heat;
		s.Ball.Radius = Ball.Radius;
		s.Ball.Owner = static_cast<std::int8_t>(Owner);
		s.Ball.LastTouch = static_cast<std::int8_t>(LastTouch);
		s.Ball.Super = SuperShot;
		s.Ball.Burning = Burning;
		s.Ball.SuperTeam = static_cast<std::uint8_t>(Shooter >= 0 ? TeamOf(Shooter) : LastTeam);
		s.Super = Meter;
		s.Cuts = Cuts;
		s.HazardCount = static_cast<std::uint8_t>(std::min<std::size_t>(Hazards.size(), MaxHazards));

		for (std::size_t i = 0; i < MaxHazards; ++i)
		{
			HazardView& view = s.Hazards[i];

			if (i >= s.HazardCount)
			{
				view.Kind = HazardKind::None;
				continue;
			}

			const Hazard& hazard = Hazards[i];
			view = { hazard.Kind, static_cast<std::uint8_t>(hazard.Team), hazard.At, hazard.Target, hazard.Heading, hazard.Radius, hazard.Age, hazard.Life };
		}
	}

	// --- The outside.

	Match::Match(const MatchSetup& setup) : core(std::make_unique<MatchCore>(setup)) {}

	Match::~Match() = default;
	Match::Match(Match&&) noexcept = default;
	Match& Match::operator=(Match&&) noexcept = default;

	void Match::Step(const std::array<PlayerInput, 2>& inputs) { core->Step(inputs); }

	const MatchSnapshot& Match::View() const { return core->Shown; }

	std::vector<MatchEvent> Match::TakeEvents() { return std::exchange(core->Events, {}); }

	const MatchSetup& Match::Setup() const { return core->Setup; }

	const Pitch& Match::Field() const { return core->Field; }

	void Match::SetTuning(const Tuning& tuning) { core->Setup.Tune = tuning; }

	void Match::SetRules(const MatchRules& rules)
	{
		MatchRules next = Sanitize(rules);
		const MatchRules& now = core->Setup.Rules;
		// What the ground was laid out for stays until the next match.
		next.TeamSize = now.TeamSize;
		next.PitchSize = now.PitchSize;
		next.Goals = now.Goals;
		next.Walls = now.Walls;
		next.Halves = now.Halves;
		core->Setup.Rules = next;
	}

	void Match::SetWeather(const Weather& weather) { core->Setup.Sky = weather; }

	void Match::SetControl(int team, Control control) { core->Setup.Controls[static_cast<std::size_t>(team & 1)] = control; }

	void Match::SetStyle(int team, const Style& style) { core->Sides[static_cast<std::size_t>(team & 1)].Play = style; }

	const Style& Match::GetStyle(int team) const { return core->Sides[static_cast<std::size_t>(team & 1)].Play; }

	void Match::ContinueFromGoal()
	{
		if (core->Now == Phase::Goal || core->Now == Phase::HalfTime)
		{
			core->GoalSeen = true;
		}
	}

	void MatchCore::SkipAhead()
	{
		// Straight to the ball, and no thinking it over.
		if (Taker >= 0 && !TakerReady)
		{
			++Cuts;
			Everyone(
				[&](Runner& runner)
				{
					runner.At = SetPieceSpot(runner);
					runner.Velocity = { 0.0f, 0.0f };
					runner.Heading = HeadingOf(DeadSpot - runner.At + glm::vec2(1.0e-3f, 0.0f));

					if (!runner.Free())
					{
						Begin(runner, runner.Kind == Role::Keeper ? Action::KeeperReady : Action::Move, 1.0f, 0.5f);
						runner.Height = runner.Rise = 0.0f;
					}
				});
		}

		DeadWait = std::min(DeadWait, 0.25f);
	}

	bool MatchCore::Skip()
	{
		switch (Now)
		{
		case Phase::WalkOn:
			PhaseTime = WalkOnSeconds;
			return true;
		case Phase::Goal:
		case Phase::HalfTime:
			GoalSeen = true;
			return true;
		case Phase::SuddenDeathBreak:
			PhaseTime = std::max(PhaseTime, 60.0f);
			return true;
		case Phase::Stoppage:
			// The card is shown, seen or not.
			GoalSeen = true;
			PhaseTime = std::max(PhaseTime, StopLength);
			return true;
		case Phase::KickOff:
		case Phase::SetPiece:
			if (TakerReady && (Setup.Controls[static_cast<std::size_t>(DeadTeam)] == Control::Person || BoxTime + 0.3f > DeadWait))
			{
				return false;
			}

			SkipAhead();
			return true;
		default:
			return false;
		}
	}

	bool Match::Skip() { return core->Skip(); }

	void Match::SkipIntro()
	{
		if (core->Now == Phase::WalkOn)
		{
			core->PhaseTime = WalkOnSeconds;
		}
	}

	bool Match::Over() const { return core->Finished; }

	int Match::Winner() const { return core->WinnerSide; }

	std::array<int, 2> Match::Score() const { return core->Score; }

	const TeamStats& Match::Stats(int team) const { return core->Stats[static_cast<std::size_t>(team & 1)]; }

	const PlayerStats& Match::StatsOf(int player) const { return core->Numbers[static_cast<std::size_t>(std::clamp(player, 0, MaxPlayers - 1))]; }

	const std::vector<GoalRecord>& Match::Goals() const { return core->Goals; }

	int Match::Best() const
	{
		int best = 1;

		for (int i = 0; i < MaxPlayers; ++i)
		{
			if (SlotOf(i) < core->Setup.Rules.TeamSize && core->Numbers[static_cast<std::size_t>(i)].Rating > core->Numbers[static_cast<std::size_t>(best)].Rating)
			{
				best = i;
			}
		}

		return best;
	}

	float Match::Minute() const { return core->MinuteNow(); }

	std::string PlayerName(int team, int slot)
	{
		const TeamInfo& info = GetTeam(team);

		if (slot == 1)
		{
			return info.Captain;
		}

		std::string name = info.Minion;

		// One of them: "Coalies" is a Coalie, "Kits" a Kit, "Barnacles" a Barnacle.
		if (!name.empty() && name.back() == 's')
		{
			name.pop_back();
		}

		return name + " " + std::to_string(ShirtNumber(slot));
	}

	int ShirtNumber(int slot)
	{
		constexpr int numbers[] = { 1, 10, 9, 7, 4, 8, 11, 6, 5, 3, 2 };
		return numbers[std::clamp(slot, 0, MaxPerTeam - 1)];
	}

	void PlayOut(Match& match, const std::atomic<bool>* stop)
	{
		// An hour and a half of match time: nothing lasts that long.
		for (int tick = 0; tick < 60 * 60 * 90 && !match.Over() && !(stop && stop->load(std::memory_order_relaxed)); ++tick)
		{
			match.Step();
			match.ContinueFromGoal();
		}
	}

} // namespace SuperStrikers
