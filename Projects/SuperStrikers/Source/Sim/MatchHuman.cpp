#include "Sim/MatchCore.h"

// A person's stick and buttons, turned into the same orders the computer gives. Whatever helps
// (whom a pass is meant for, the first step towards it, a button pressed a moment early) helps
// here and nowhere else.
namespace SuperStrikers
{

	namespace
	{

		constexpr float BufferSeconds = 1.15f; // A button pressed before the ball comes still counts.
		constexpr float LetGoSeconds = 0.12f;  // Chip and driven, let go together with the shot.
		constexpr float DrivenHeight = 0.32f;  // Under a diving keeper's hands, but into any leg on the way.
		constexpr float DrivenExtra = 0.25f;   // Of a full wind-up.
		constexpr float ClearBelow = 0.6f;	   // Near the own goal, a shot wound up less than this is a clearance.

		bool Fresh(bool now, bool before) { return now && !before; }

		float Squash(float v) { return 1.0f / (1.0f + std::exp(-v)); }

		bool MeetsWhileSwinging(Action doing)
		{
			return doing == Action::ShortPass || doing == Action::LongPass || doing == Action::Shot || doing == Action::Finesse || doing == Action::Chip || doing == Action::Volley || doing == Action::Header || doing == Action::BicycleKick;
		}

	} // namespace

	void MatchCore::AimPass(const Runner& from, const glm::vec2& stick, Do what, Order& order) const
	{
		const bool far = what == Do::Lob;
		const bool aimed = Length(stick) > 0.25f;
		const float help = Tune(Slider::AimHelp, from.Team);
		const glm::vec2 start = Flat(Ball.Position);
		const glm::vec2 to = aimed ? Unit(stick) : HeadingVector(from.Heading);
		const glm::vec2 most(Field.HalfLength - 0.6f, Field.HalfWidth - 0.6f);
		const float pace = order.Power > 0.9f ? 14.0f : 11.4f; // As it arrives.
		float worth = -1.0e9f;
		glm::vec2 there(0.0f);
		order.Target = -1;
		order.Exact = true;
		order.Pace = pace;

		Each(from.Team,
			[&](const Runner& mate)
			{
				if (mate.Index == from.Index || mate.Down())
				{
					return;
				}

				glm::vec2 at = mate.At;

				for (int i = 0; i < 3; ++i)
				{
					const float d = Dist(start, at);
					const float t = far ? 0.66f + 0.032f * d : d / (0.5f * (SolveRoll(d, pace, World) + pace) * Tune(Slider::PassSpeed, from.Team));
					at = glm::clamp(mate.At + mate.Velocity * std::min(t, 1.5f) * 0.9f, -most, most);
				}

				const glm::vec2 gap = at - start;
				const float d = Length(gap);
				const float off = std::min(std::abs(WrapAngle(HeadingOf(gap) - HeadingOf(to))), std::abs(WrapAngle(HeadingOf(mate.At - start) - HeadingOf(to))));

				if (d < 1.6f || (aimed && off > 0.66f))
				{
					return; // Not over there.
				}

				// The way the stick points decides. Only between two who are both there does it matter who is freer.
				float score = -(aimed ? 3.4f : 1.0f) * off - 0.018f * std::abs(d - (far ? 15.0f : 9.0f)) + (aimed ? 0.40f : 0.9f) * PassOdds(from, at, mate.Index, 15.0f, far);
				score -= Setup.Rules.Offside && OffsideAt(from.Team, mate.At) ? 0.35f : 0.0f;
				score -= mate.Kind == Role::Keeper && !mate.Upfield ? 0.45f : 0.0f;

				if (score > worth)
				{
					worth = score;
					order.Target = mate.Index;
					there = at;
				}
			});

		if (order.Target < 0)
		{
			// Nobody there: into the space, for whoever can get to it.
			float run = far ? 16.0f : 11.0f;
			run = to.x > 0.01f ? std::min(run, (most.x - start.x) / to.x) : (to.x < -0.01f ? std::min(run, (-most.x - start.x) / to.x) : run);
			run = to.y > 0.01f ? std::min(run, (most.y - start.y) / to.y) : (to.y < -0.01f ? std::min(run, (-most.y - start.y) / to.y) : run);
			order.Aim = start + to * std::max(run, 2.0f);
			order.Pace = 4.0f;
			float soonest = 2.6f;
			Each(from.Team,
				[&](const Runner& mate)
				{
					if (mate.Index != from.Index && mate.Kind != Role::Keeper && !mate.Down())
					{
						if (const float t = ReachTime(mate, order.Aim); t < soonest)
						{
							soonest = t;
							order.Target = mate.Index;
						}
					}
				});
			return;
		}

		if (aimed)
		{
			// Round where they will be: nearer to where the stick says, and out of reach of whoever is close
			// to them, as far as they get to it in time themselves.
			const Runner& mate = R(order.Target);
			const glm::vec2 line = start + to * Dist(start, there);
			const glm::vec2 pull = Unit(line - there, { 0.0f, 0.0f });
			const float slack = Dist(line, there);
			glm::vec2 best = there;
			float most1 = -1.0e9f;

			const auto weigh = [&](const glm::vec2& raw)
			{
				const glm::vec2 at = glm::clamp(raw, -most, most);
				const float d = Dist(start, at);
				const float flight = far ? 0.66f + 0.032f * d : d / (0.5f * (SolveRoll(d, pace, World) + pace) * Tune(Slider::PassSpeed, from.Team));
				const float late = std::max(0.0f, ReachTime(mate, at) - flight - 0.12f);
				const float off = std::abs(WrapAngle(HeadingOf(at - start) - HeadingOf(to)));
				const float odds = PassOdds(from, at, -1, 15.0f, far);

				if (const float value = Mix(0.4f, 1.0f, std::min(help, 1.0f)) * odds - 1.5f * off - 2.5f * late; value > most1)
				{
					most1 = value;
					best = at;
				}
			};
			weigh(there);
			weigh(there + pull * std::min(slack, 0.8f));
			weigh(there + pull * std::min(slack, 1.6f));
			weigh(there + pull * std::min(slack, 2.6f));

			for (int i = 0; i < 8; ++i)
			{
				const glm::vec2 way = HeadingVector(static_cast<float>(i) * Pi * 0.25f);
				weigh(there + way * 0.9f);
				weigh(there + way * 1.9f);
			}

			there = best;
		}

		order.Aim = glm::clamp(there, -most, most);
	}

	void MatchCore::AimThrough(const Runner& from, const glm::vec2& stick, bool lofted, Order& order) const
	{
		const float side = Pitch::Side(from.Team);
		const bool aimed = Length(stick) > 0.25f;
		const glm::vec2 start = Flat(Ball.Position);
		const glm::vec2 to = aimed ? Unit(stick) : HeadingVector(from.Heading);
		const glm::vec2 goal(Field.AttackX(from.Team), 0.0f);
		const glm::vec2 most(Field.HalfLength - 1.0f, Field.HalfWidth - 0.9f);
		const Runner& keeper = R(PlayerIndex(1 - from.Team, 0));
		const float quick = Tune(Slider::PassSpeed, from.Team);
		float worth = -1.0e9f;
		order.Exact = true;

		Each(from.Team,
			[&](const Runner& mate)
			{
				if (mate.Index == from.Index || mate.Down() || mate.Kind == Role::Keeper || std::abs(WrapAngle(HeadingOf(mate.At - start) - HeadingOf(to))) > 1.15f)
				{
					return;
				}

				// In front of them, three ways: how they run, at the goal, and where the stick points.
				const glm::vec2 run = Length(mate.Velocity) > 1.5f ? Unit(mate.Velocity) : Unit(goal - mate.At);

				for (const glm::vec2& way : { Unit(run + Unit(goal - mate.At) * 0.35f), Unit(goal - mate.At), Unit(to + run * 0.4f) })
				{
					for (float ahead = 2.5f; ahead < 13.0f; ahead += 1.5f)
					{
						const glm::vec2 at = mate.At + way * ahead;

						if (std::abs(at.x) > most.x || std::abs(at.y) > most.y)
						{
							break;
						}

						const float off = std::abs(WrapAngle(HeadingOf(at - start) - HeadingOf(to)));

						if (aimed && off > 0.60f)
						{
							continue;
						}

						const float d = Dist(start, at);
						const float needs = ReachTime(mate, at);
						// As hard as it can be hit and still be there for them.
						float pace = 8.5f;
						float flight = 0.0f;

						for (; pace > 3.0f; pace -= 1.1f)
						{
							flight = lofted ? 0.66f + 0.032f * d : d / (0.5f * (SolveRoll(d, pace, World) + pace) * quick);

							if (lofted || flight >= needs - 0.12f)
							{
								break;
							}
						}

						const float late = std::max(0.0f, needs - flight - 0.10f);
						float rival = 1.0e9f;
						Each(1 - from.Team, [&](const Runner& other) { rival = other.Down() ? rival : std::min(rival, ReachTime(other, at) + (other.Index == keeper.Index ? -0.1f : 0.15f)); });
						const float clear = Squash((rival - std::max(flight, needs)) / 0.22f);
						float score = -3.0f * off - 1.6f * late + 1.5f * clear + 0.7f * PassOdds(from, at, -1, 15.0f, lofted) + 0.05f * side * (at.x - mate.At.x) + 0.6f * Threat(from.Team, at);
						score -= Setup.Rules.Offside && OffsideAt(from.Team, mate.At) ? 0.8f : 0.0f;

						if (score > worth)
						{
							worth = score;
							order.Target = mate.Index;
							order.Aim = at;
							order.Pace = std::max(pace, 3.4f);
						}
					}
				}
			});

		if (worth < -1.0e8f)
		{
			AimPass(from, stick, lofted ? Do::Lob : Do::Pass, order);
		}
	}

	void MatchCore::Follow(Runner& runner, const glm::vec2& stick)
	{
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];
		Kick& plan = runner.Plan;

		if (Length(stick) > 0.35f)
		{
			side.KickStick = stick;
		}

		if (plan.What == Do::Shoot || plan.What == Do::Finesse || plan.What == Do::ChipShot)
		{
			if (std::abs(stick.y) > 0.25f)
			{
				plan.Aim.y = std::clamp(stick.y * 1.4f, -1.0f, 1.0f) * (Field.GoalHalfWidth - 0.28f);
			}

			return;
		}

		if (plan.What == Do::Pass || plan.What == Do::Lob || plan.What == Do::Through)
		{
			Order order;
			order.Power = plan.Power;
			plan.What == Do::Through ? AimThrough(runner, side.KickStick, plan.Lofted, order) : AimPass(runner, side.KickStick, plan.What, order);
			plan.Aim = order.Aim;
			plan.Target = order.Target;
			plan.Pace = order.Pace;
		}
	}

	void MatchCore::ChooseControlled(int team, const PlayerInput& input, float dt)
	{
		Side& side = Sides[static_cast<std::size_t>(team)];
		side.SwitchHold = std::max(0.0f, side.SwitchHold - dt);

		if (side.Controlled >= 0 && !R(side.Controlled).Playing())
		{
			side.Controlled = -1;
		}

		if (Now != Phase::Play)
		{
			if (DeadTeam == team && Taker >= 0)
			{
				side.Controlled = Taker;
				return;
			}
		}
		else if (Owner >= 0 && TeamOf(Owner) == team)
		{
			side.Controlled = Owner;
			return;
		}
		else if (Owner < 0 && LastTeam == team && PassTo >= 0 && TeamOf(PassTo) == team && side.ReceiverLeft > 0.0f && R(PassTo).Playing())
		{
			if (side.Controlled != PassTo)
			{
				side.Controlled = PassTo;
				side.SwitchHold = 0.5f;
			}

			return;
		}

		const auto usable = [&](const Runner& runner) { return runner.Kind != Role::Keeper || runner.Upfield; };
		const glm::vec2 flick = input.Skill;
		const bool flicked = Length(flick) > 0.6f && Length(side.Before.Skill) <= 0.6f;
		// One button may be both: while the ball is on its way to one of ours it is the pass.
		const bool passes = Fresh(input.Pass, side.Before.Pass) && Owner < 0 && LastTeam == team;
		const bool asked = Fresh(input.Switch, side.Before.Switch) && !passes;
		int best = -1;
		float worth = -1.0e9f;

		if (flicked && side.Controlled >= 0)
		{
			// The one over there.
			const Runner& from = R(side.Controlled);
			Each(team,
				[&](const Runner& mate)
				{
					if (mate.Index == from.Index || !usable(mate))
					{
						return;
					}

					const glm::vec2 gap = mate.At - from.At;
					const float score = glm::dot(Unit(gap), Unit(flick)) * 3.0f - Length(gap) * 0.06f;

					if (score > worth && glm::dot(Unit(gap), Unit(flick)) > 0.3f)
					{
						worth = score;
						best = mate.Index;
					}
				});

			if (best >= 0)
			{
				side.Controlled = best;
				side.SwitchHold = 1.4f;
			}

			return;
		}

		Each(team,
			[&](const Runner& mate)
			{
				if (!usable(mate) || (asked && mate.Index == side.Controlled))
				{
					return;
				}

				float score = -MeetTime(mate);

				if (Owner >= 0)
				{
					score -= Pitch::Side(team) * (mate.At.x - Ball.Position.x) > 0.5f ? 0.6f : 0.0f;
				}

				if (score > worth)
				{
					worth = score;
					best = mate.Index;
				}
			});

		if (best < 0)
		{
			return;
		}

		const bool lost = side.Controlled < 0 || !usable(R(side.Controlled));
		// On its own only when it is plain: the ball has gone somewhere else entirely.
		const bool better = side.SwitchHold <= 0.0f && side.Controlled >= 0 && side.Controlled != best && (Owner < 0 || Dist(R(side.Controlled).At, Flat(Ball.Position)) > 7.0f)
			&& worth > -MeetTime(R(side.Controlled)) + 0.8f && R(side.Controlled).Free();

		if (asked || lost || better)
		{
			side.Controlled = best;
			side.SwitchHold = asked ? 1.6f : 0.7f;
		}
	}

	Order MatchCore::ReadPerson(int team, const PlayerInput& input, float dt)
	{
		Side& side = Sides[static_cast<std::size_t>(team)];
		const PlayerInput was = side.Before;
		side.Before = input;
		Runner& runner = R(side.Controlled);
		const glm::vec2 heading = HeadingVector(runner.Heading);
		const glm::vec2 goal(Field.AttackX(team), 0.0f);
		bool pass = Fresh(input.Pass, was.Pass);
		bool shoot = Fresh(input.Shoot, was.Shoot);
		bool lob = Fresh(input.Lob, was.Lob);
		bool through = Fresh(input.Through, was.Through);
		side.ChipLeft = input.Chip ? LetGoSeconds : std::max(0.0f, side.ChipLeft - dt);
		side.DrivenLeft = input.Driven ? LetGoSeconds : std::max(0.0f, side.DrivenLeft - dt);
		const bool chip = side.ChipLeft > 0.0f;
		const bool driven = side.DrivenLeft > 0.0f;
		const bool full = chip && driven;
		side.CallPress = input.Driven && Owner >= 0 && TeamOf(Owner) != team;
		side.ShootSpent = side.ShootSpent && input.Shoot;
		const bool shooting = input.Shoot && !side.ShootSpent;
		Order order;
		order.Move = input.Move;
		order.Sprint = input.Sprint;
		order.Close = input.Close;

		if (Fresh(input.Swap, was.Swap) && side.Powers[1] != PowerUp::None)
		{
			std::swap(side.Powers[0], side.Powers[1]);
		}

		R(PlayerIndex(team, 0)).Rushing = input.Rush || (R(PlayerIndex(team, 0)).Rushing && Owner >= 0 && TeamOf(Owner) != team);

		// Where a shot goes: the stick's way across, or the open side when it says nothing.
		const auto aimShot = [&]()
		{
			const float across = input.Move.y;

			if (std::abs(across) > 0.25f)
			{
				// The corner the stick points to, now.
				runner.ShotAim = std::clamp(across * 1.4f, -1.0f, 1.0f) * (Field.GoalHalfWidth - 0.28f);
			}
			else if (runner.Doing != Action::ChargeShot || runner.Charge < 0.05f)
			{
				float height = 0.0f;
				PickShot(runner, runner.ShotAim, height);
			}

			const float up = SmoothStep(0.25f, 1.0f, runner.Charge);
			runner.ShotHeight = Mix(0.22f, Field.GoalHeight * 0.86f, up);
		};

		// What a shot becomes with what is held beside it.
		const auto shotOrder = [&](float charge)
		{
			order.What = full || driven ? Do::Shoot : chip ? Do::ChipShot : input.Close ? Do::Finesse : Do::Shoot;
			order.Aim = { goal.x, order.What == Do::ChipShot ? runner.ShotAim * 0.8f : runner.ShotAim };
			order.Height = driven && !full ? DrivenHeight : runner.ShotHeight;
			order.Power = driven && !full ? std::min(1.0f, charge + DrivenExtra) : charge;
			order.Acrobatic = input.Close;
			order.Exact = true;
		};

		const auto passOrder = [&](Do what)
		{
			order.Power = driven && !chip ? 1.0f : 0.5f;
			// Lifted, a pass is a short lob. Driven, a cross stays on the ground.
			order.What = what == Do::Pass && chip ? Do::Lob : what == Do::Lob && driven && !chip ? Do::Pass : what;
			order.Lofted = what == Do::Through && chip;
			side.KickStick = input.Move;
			what == Do::Through ? AimThrough(runner, input.Move, order.Lofted, order) : AimPass(runner, input.Move, order.What, order);
		};

		if (Now != Phase::Play)
		{
			// A dead ball. Walks there alone; then the stick aims and a button takes it.
			const glm::vec2 way = SetPieceSpot(runner) - runner.At;
			const bool mine = DeadTeam == team && runner.Index == Taker;

			if (!mine || !TakerReady)
			{
				const float d = Length(way);
				order.Move = d > 0.25f ? Unit(way) * std::min(1.0f, d * 0.8f) : glm::vec2(0.0f);
				order.Sprint = d > 5.0f;
				order.Close = false;
				return order;
			}

			if (runner.Doing != Action::SetPieceWait && runner.Doing != Action::ThrowInHold)
			{
				return order;
			}

			const bool throwing = DeadKind == Restart::ThrowIn;

			if (DeadKind == Restart::Penalty || (shoot && !throwing))
			{
				if (shoot || (pass && DeadKind == Restart::Penalty))
				{
					runner.Charge = 0.55f;
					aimShot();
					shotOrder(DeadKind == Restart::Penalty ? 0.5f : 0.65f);
					runner.ShotHeight = order.Height;
					order.Target = -1;
					order.Power = full ? 0.95f : order.Power;
					TakeSetPiece(order);
				}
			}
			else if (pass || lob || through)
			{
				passOrder(lob ? Do::Lob : (through ? Do::Through : Do::Pass));
				order.What = order.Lofted ? Do::Lob : order.What;
				TakeSetPiece(order);
			}

			Order hold;
			hold.Move = input.Move;
			return hold;
		}

		if (Fresh(input.Ability, was.Ability))
		{
			// The captain's own, from wherever the captain is.
			UseAbility(R(PlayerIndex(team, 1)));
		}

		if (Fresh(input.Power, was.Power))
		{
			UsePower(runner);
		}

		if (!runner.Free() && !runner.Struck && runner.Plan.Exact && MeetsWhileSwinging(runner.Doing))
		{
			Follow(runner, input.Move);
		}

		if (Owner == runner.Index)
		{
			side.Holding = false;
			side.BufferLeft -= dt;
			const bool hands = runner.Doing == Action::KeeperHold;

			if (!runner.Free() && !hands && runner.Doing != Action::ChargeShot && (pass || lob || through || shoot))
			{
				// Still busy with something: as soon as the feet are free.
				const bool same = MeetsWhileSwinging(runner.Doing) && !runner.Struck;
				side.Buffered = same ? Do::Nothing : shoot ? Do::Shoot : (lob ? Do::Lob : (through ? Do::Through : Do::Pass));
				side.BufferLeft = 0.7f;
				side.BufferPower = 0.15f;
			}
			else if (side.Buffered != Do::Nothing && side.BufferLeft > 0.0f && runner.Free())
			{
				if (side.Buffered == Do::Shoot && !input.Shoot)
				{
					runner.Charge = side.BufferPower;
					aimShot();
					shotOrder(side.BufferPower);
					runner.Charge = 0.0f;
					side.Buffered = Do::Nothing;
					return order;
				}

				pass = pass || side.Buffered == Do::Pass;
				lob = lob || side.Buffered == Do::Lob;
				through = through || side.Buffered == Do::Through;
				side.Buffered = Do::Nothing;
			}
			else if (runner.Free() || side.BufferLeft <= 0.0f)
			{
				side.Buffered = Do::Nothing;
			}

			if (runner.Doing == Action::ChargeShot)
			{
				aimShot();
				shotOrder(runner.Charge);

				if (pass || lob)
				{
					order.What = Do::Skill; // A shot that never was.
					order.Move1 = SkillMove::FakeShot;
					order.Aim.x = Cross(heading, input.Move) >= 0.0f ? 1.0f : -1.0f;
					return order;
				}

				if (shooting || (full && runner.Charge < 1.0f))
				{
					order.What = Do::BeginShot; // With both held a tap is enough. It takes as long.
					order.Aim = { goal.x, runner.ShotAim };
					order.Height = runner.ShotHeight;
				}
				else if (Pitch::Side(team) * runner.At.x < -Field.HalfLength / 3.0f && runner.Charge < ClearBelow && !chip && !driven && !input.Close)
				{
					const glm::vec2 most(Field.HalfLength - 1.2f, Field.HalfWidth - 0.8f);
					order.What = Do::Clear;
					order.Aim = glm::clamp(runner.At + (Length(input.Move) > 0.25f ? Unit(input.Move) : Unit(goal - runner.At)) * 24.0f, -most, most);
					order.Power = 0.8f;
				}

				return order;
			}

			if (hands && runner.HoldTime > 5.0f)
			{
				Release(runner);
				return order;
			}

			if (pass)
			{
				passOrder(Do::Pass);

				if (input.Sprint && !hands && order.Target >= 0)
				{
					// Given at a sprint, it is given and gone: this one keeps running for the return.
					const float side0 = Pitch::Side(team);
					const glm::vec2 most(Field.HalfLength - 2.0f, Field.HalfWidth - 1.5f);
					runner.RunTo = glm::clamp(runner.At + Unit(glm::vec2(side0, 0.0f) + (Length(input.Move) > 0.25f ? Unit(input.Move) : heading) * 0.5f) * 11.0f, -most, most);
					runner.RunLeft = 1.9f;
					runner.Spot = runner.RunTo;
					runner.SpotSprint = true;
				}
			}
			else if (through)
			{
				passOrder(Do::Through);
			}
			else if (lob)
			{
				const bool near = Dist(runner.At, goal) < 17.0f && Pitch::Side(team) * runner.At.x > 0.0f;

				if (input.Close && near && !hands)
				{
					aimShot();
					order.What = Do::ChipShot;
					order.Aim = { goal.x, runner.ShotAim * 0.8f };
					order.Power = 0.5f;
				}
				else
				{
					passOrder(Do::Lob);
				}
			}
			else if (shooting)
			{
				if (hands)
				{
					order.What = Do::Clear;
					order.Aim = runner.At + (Length(input.Move) > 0.25f ? Unit(input.Move) : Unit(goal - runner.At)) * 24.0f;
					order.Power = 0.8f;
				}
				else
				{
					aimShot();
					order.What = Do::BeginShot;
					order.Aim = { goal.x, runner.ShotAim };
					order.Height = runner.ShotHeight;
				}
			}
			else if (!hands)
			{
				// The other stick, or the button for it with the first: read against the way the player faces.
				const auto flick = [&](const PlayerInput& from) { return !from.Trick ? from.Skill : Length(from.Move) > 0.25f ? Unit(from.Move) : -heading; };
				const glm::vec2 stick = flick(input);

				if (input.Close && Length(input.Move) < 0.3f && runner.Doing == Action::Move)
				{
					// Stood over it with somebody near: the back is turned to them, the ball kept beyond it.
					glm::vec2 from(0.0f);
					Each(1 - team,
						[&](const Runner& other)
						{
							const glm::vec2 gap = runner.At - other.At;
							const float d = Length(gap);
							from += d < 2.6f && d > 0.05f && !other.Down() ? gap / d * (2.6f - d) : glm::vec2(0.0f);
						});

					if (Length(from) > 0.1f)
					{
						runner.Heading = WrapAngle(runner.Heading + std::clamp(WrapAngle(HeadingOf(from) - runner.Heading), -6.0f * dt, 6.0f * dt));
					}
				}

				if (Length(stick) > 0.6f && Length(flick(was)) <= 0.6f)
				{
					const float turn = WrapAngle(HeadingOf(stick) - runner.Heading);
					const float off = std::abs(turn);
					const bool still = Length(runner.Velocity) < 1.6f;
					const float wall = Field.HalfWidth - std::abs(runner.At.y);
					bool blocked = false;
					Each(1 - team,
						[&](const Runner& other)
						{
							const glm::vec2 to = other.At - runner.At;
							blocked = blocked || (Length(to) < 2.0f && glm::dot(Unit(to), heading) > 0.75f && !other.Down());
						});

					if (input.Chip && !runner.Down() && AtFeet(runner) && Dist(Flat(Ball.Position), runner.At) < 1.2f)
					{
						PopUp(runner, runner.Velocity * 0.85f + stick * (still ? 0.7f : 1.4f));
						return order;
					}

					if (input.Sprint && !input.Close && !blocked && off < 1.0f && !still && AtFeet(runner) && Dist(Flat(Ball.Position), runner.At) < 1.3f)
					{
						KnockOn(runner, Unit(stick));
						return order;
					}

					order.What = Do::Skill;
					order.Aim.x = turn >= 0.0f ? 1.0f : -1.0f;
					const bool high = Ball.Position.y > 0.5f;

					if (off < 0.45f)
					{
						order.Move1 = input.Close ? (high ? SkillMove::SombreroFlick : SkillMove::Rainbow) : (blocked ? SkillMove::Nutmeg : SkillMove::HeelFlick);
					}
					else if (off < 1.15f)
					{
						order.Move1 = input.Close ? SkillMove::HeelToHeel : SkillMove::BodyFeint;
					}
					else if (off < 1.95f)
					{
						const bool boards = Field.Walls && wall < 2.4f && std::sin(HeadingOf(stick)) * runner.At.y > 0.0f;
						order.Move1 = boards ? SkillMove::WallPop : (input.Close ? SkillMove::ElasticoOut : (still ? SkillMove::BallRoll : SkillMove::StepOver));
					}
					else if (off < 2.65f)
					{
						order.Move1 = SkillMove::Roulette;
					}
					else
					{
						order.Move1 = input.Close ? (still ? SkillMove::AroundWorld : SkillMove::Scoop) : SkillMove::DragBack;
					}
				}
			}

			return order;
		}

		// Without it. On its way here: whatever is pressed now happens when it comes.
		const bool coming = Owner < 0 && (PassTo == runner.Index || LastTeam == team);
		side.BufferLeft -= dt;

		if (Owner >= 0 || PassTo != runner.Index || (side.Holding && Length(input.Move - side.HeldStick) > 0.5f && Length(input.Move) > 0.25f))
		{
			side.Holding = false;
		}

		// Still pushed the way the pass was sent, the stick means the pass: the one it goes to comes for it.
		const bool gives = side.Holding || (side.Buffered != Do::Nothing && Owner < 0);
		const auto toBall = [&]()
		{
			glm::vec2 meet(0.0f);
			const float t = MeetTime(runner, &meet);
			// Meets the ball unless the stick says otherwise, and bends towards it even then.
			const glm::vec2 way = meet - runner.At;
			const float d = Length(way);

			if (Length(input.Move) < 0.2f || gives)
			{
				order.Move = (coming || gives) && d > 0.15f ? Unit(way) * std::min(1.0f, d * 1.6f) : glm::vec2(0.0f);
				order.Sprint = input.Sprint || t > 0.55f || side.Buffered != Do::Nothing;
				order.Close = false;
			}
			else if (d > 0.25f)
			{
				// Run roughly at it and the last of the way is found: the surer, the nearer it is and the more
				// the stick already points there. Pushed the other way, it stays the person's own business.
				// Up in the air it comes down somewhere else than where it is seen: run at either will do.
				const glm::vec2 seen = Flat(Ball.Position) - runner.At;
				const float agrees = std::max(glm::dot(Unit(input.Move), Unit(way)), PassTo == runner.Index ? glm::dot(Unit(input.Move), Unit(seen)) : -1.0f);
				const float ball = Dist(Flat(Ball.Position), runner.At);
				float help = SmoothStep(-0.15f, 0.65f, agrees) * Mix(0.92f, 0.55f, SmoothStep(3.0f, 13.0f, ball));
				// Meant for this one: only a stick pulled right away from it says no.
				help = PassTo == runner.Index ? std::max(help, 0.88f * SmoothStep(-0.75f, -0.25f, agrees)) : help;
				help = std::min(0.98f, help * (PassTo == runner.Index ? 1.0f : 0.95f) * Tune(Slider::LooseHelp, team));
				const glm::vec2 bent = Unit(Unit(input.Move) * (1.0f - help) + Unit(way) * help, Unit(input.Move));
				// Not past it at full tilt either.
				const float early = t > 0.05f && help > 0.4f && ball < 3.0f ? std::clamp(d / (t * std::max(1.0f, TopSpeed(runner, input.Sprint))) + 0.25f, 0.35f, 1.0f) : 1.0f;
				order.Move = bent * Length(input.Move) * early;
			}
		};


		// Near enough to run onto it, or on its way here: a button now is for when it is reached.
		if (coming || (Owner < 0 && MeetTime(runner) < 1.15f && Dist(Flat(Ball.Position), runner.At) < 9.0f))
		{
			if (pass || through || lob || shoot)
			{
				side.Buffered = shoot ? Do::Shoot : (lob ? Do::Lob : (through ? Do::Through : Do::Pass));
				side.BufferLeft = BufferSeconds;
				side.BufferPower = 0.15f;
			}

			if (side.Buffered == Do::Shoot && (input.Shoot || full))
			{
				side.BufferPower = std::min(1.0f, side.BufferPower + dt / (ChargeSeconds * Tune(Slider::ChargeTime, team)));
				side.BufferLeft = std::max(side.BufferLeft, 0.2f);
			}

			if (side.BufferLeft <= 0.0f)
			{
				side.Buffered = Do::Nothing;
			}

			if (side.Buffered != Do::Nothing && runner.Free() && runner.NoTouch <= 0.0f)
			{
				if (float in = 0.0f; FindContact(runner, input.Close, in))
				{
					if (side.Buffered == Do::Shoot)
					{
						runner.Charge = side.BufferPower;
						aimShot();
						shotOrder(side.BufferPower);
						runner.Charge = 0.0f;
					}
					else
					{
						passOrder(side.Buffered);
					}

					side.Buffered = Do::Nothing;
					PlanKick(runner, order, true, in);
					return {};
				}
			}

			toBall();
			return order;
		}

		side.Buffered = Do::Nothing;

		if (Owner < 0 && Length(input.Move) > 0.2f && MeetTime(runner) < 2.6f)
		{
			toBall(); // Nobody's: a race.
		}

		if (!runner.Free())
		{
			return order;
		}

		if (Fresh(input.Tackle, was.Tackle))
		{
			side.ShootSpent = input.Shoot;
			order.What = Do::Tackle;
			order.Target = Owner;
		}
		else if (Fresh(input.Slide, was.Slide))
		{
			order.What = Do::Slide;
			const glm::vec2 to = Flat(Ball.Position) - runner.At;
			const glm::vec2 want = Length(input.Move) > 0.25f ? Unit(input.Move) : heading;
			order.Aim = Length(to) < 4.0f && glm::dot(Unit(to), want) > 0.6f ? Unit(want + Unit(to) * 1.5f) : want;
		}
		else if (Fresh(input.Hit, was.Hit))
		{
			// Whoever is over there, with the ball or without.
			const glm::vec2 want = Length(input.Move) > 0.25f ? Unit(input.Move) : heading;
			float worth = 0.0f;
			order.What = Do::Hit;
			order.Aim = want;
			Each(1 - team,
				[&](const Runner& other)
				{
					const glm::vec2 to = other.At - runner.At;
					const float d = Length(to);

					if (d < 3.4f && !other.Down())
					{
						const float score = glm::dot(Unit(to), want) + 0.4f * (3.4f - d) / 3.4f + (other.Index == Owner ? 0.25f : 0.0f);

						if (score > std::max(worth, 0.45f))
						{
							worth = score;
							order.Target = other.Index;
						}
					}
				});
		}
		else if (input.Close && Owner >= 0)
		{
			// Holding the jockey button keeps the body between them and the goal.
			const Runner& man = R(Owner);

			if (Length(input.Move) < 0.2f && Dist(man.At, runner.At) < 7.0f)
			{
				const glm::vec2 stand = man.At + man.Velocity * 0.2f + Unit(-goal - man.At) * 1.6f - runner.At;
				order.Move = Unit(stand) * std::min(1.0f, Length(stand));
			}
		}

		return order;
	}

} // namespace SuperStrikers
