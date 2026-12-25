#include "Sim/MatchCore.h"

// Heads. A side is planned a few times a second (who presses, who covers, whom each marks, where the
// others show for the ball); the player on the ball weighs passing, shooting, running with it and
// showing off, all in the same coin: the chance of a goal. Nothing here cheats: difficulty is how
// soon something is seen and how often the best answer is found.
namespace SuperStrikers
{

	namespace
	{

		struct Place
		{
			float Depth; // 0 the last defender, 1 the striker.
			float Wide;	 // -1..1.
		};

		constexpr Place Shapes[9][10] = {
			{ { 0.90f, 0.0f }, { 0.15f, 0.0f } },
			{ { 1.00f, 0.0f }, { 0.35f, -0.6f }, { 0.25f, 0.6f } },
			{ { 0.74f, 0.0f }, { 0.90f, -0.62f }, { 0.78f, 0.75f }, { 0.05f, 0.0f } },
			{ { 0.78f, 0.0f }, { 0.94f, -0.6f }, { 0.76f, 0.8f }, { 0.10f, -0.38f }, { 0.10f, 0.38f } },
			{ { 1.00f, 0.0f }, { 0.65f, -0.9f }, { 0.65f, 0.9f }, { 0.42f, 0.0f }, { 0.06f, -0.45f }, { 0.06f, 0.45f } },
			{ { 1.00f, 0.0f }, { 0.68f, -0.9f }, { 0.68f, 0.9f }, { 0.45f, -0.1f }, { 0.12f, -0.65f }, { 0.12f, 0.65f }, { 0.0f, 0.0f } },
			{ { 1.00f, -0.2f }, { 0.92f, 0.3f }, { 0.60f, -0.9f }, { 0.60f, 0.9f }, { 0.45f, 0.0f }, { 0.12f, -0.7f }, { 0.12f, 0.7f }, { 0.0f, 0.0f } },
			{ { 1.00f, 0.0f }, { 0.78f, -0.85f }, { 0.78f, 0.85f }, { 0.45f, -0.3f }, { 0.45f, 0.3f }, { 0.15f, -0.85f }, { 0.15f, 0.85f }, { 0.0f, -0.28f }, { 0.0f, 0.28f } },
			{ { 1.00f, -0.2f }, { 0.96f, 0.25f }, { 0.56f, -0.9f }, { 0.56f, 0.9f }, { 0.45f, -0.25f }, { 0.45f, 0.25f }, { 0.12f, -0.85f }, { 0.12f, 0.85f }, { 0.0f, -0.28f }, { 0.0f, 0.28f } },
		};

		float Squash(float v) { return 1.0f / (1.0f + std::exp(-v)); }

	} // namespace

	float MatchCore::Skillful(int team) const
	{
		const float set = Setup.Tune.Get(Slider::Difficulty) * 0.01f;
		// A person's friends are never worse than fair.
		return Setup.Controls[static_cast<std::size_t>(team)] == Control::Person ? std::max(0.60f, set) : set;
	}

	float MatchCore::Delay(int team) const { return Mix(0.42f, 0.10f, Skillful(team)) / std::max(Tune(Slider::Reactions, team), 0.1f); }

	float MatchCore::SpaceAt(int team, const glm::vec2& at) const
	{
		float nearest = 12.0f;
		Each(1 - team,
			[&](const Runner& other)
			{
				if (!other.Down())
				{
					nearest = std::min(nearest, Dist(other.At, at));
				}
			});
		return nearest;
	}

	float MatchCore::ReachTime(const Runner& runner, const glm::vec2& at) const
	{
		const glm::vec2 to = at - runner.At;
		const float d = Length(to);
		const float top = std::max(TopSpeed(runner, true), 1.0f);
		const float along = d > 0.05f ? glm::dot(runner.Velocity, to / d) : 0.0f;
		float t = std::max(0.0f, d - 0.6f) / top + 0.30f * (1.0f - std::clamp(along / top, -1.0f, 1.0f)) * Saturate(d / 2.0f);

		if (runner.Down())
		{
			t += std::max(0.3f, runner.Length - runner.Time + 0.3f);
		}

		return t;
	}

	float MatchCore::MeetTime(const Runner& runner, glm::vec2* where) const
	{
		if (Owner >= 0)
		{
			const glm::vec2 at = Flat(Ball.Position) + R(Owner).Velocity * 0.25f;

			if (where)
			{
				*where = at;
			}

			return ReachTime(runner, at);
		}

		for (int i = 0; i < Path.Count; i += 2)
		{
			const glm::vec3& point = Path.Points[static_cast<std::size_t>(i)];
			const float t = static_cast<float>(i) * BallPath::StepSeconds - PathAge;

			if (point.y < 1.7f && t >= 0.0f && ReachTime(runner, Flat(point)) <= t)
			{
				if (where)
				{
					*where = Flat(point);
				}

				return t;
			}
		}

		const glm::vec2 last = Path.Count > 0 ? Flat(Path.Points[static_cast<std::size_t>(Path.Count - 1)]) : Flat(Ball.Position);

		if (where)
		{
			*where = last;
		}

		return ReachTime(runner, last) + 0.5f;
	}

	float MatchCore::PassOdds(const Runner& from, const glm::vec2& to, int receiver, float speed, bool lofted) const
	{
		const glm::vec2 start = from.At;
		const float d = std::max(Dist(start, to), 0.1f);
		const float flight = lofted ? 0.75f + 0.036f * d : d / std::max(speed * Tune(Slider::PassSpeed, from.Team), 2.0f);
		float odds = 1.0f;
		Each(1 - from.Team,
			[&](const Runner& other)
			{
				if (other.Down())
				{
					return;
				}

				float worst = 0.0f;

				for (int i = lofted ? 5 : 1; i <= 5; ++i)
				{
					const float share = static_cast<float>(i) * 0.2f;
					const glm::vec2 point = start + (to - start) * share;
					const float margin = ReachTime(other, point) + 0.16f - flight * share;
					worst = std::max(worst, Squash(-margin / 0.20f));
				}

				if (!lofted)
				{
					// Legs in the way need not move at all.
					const float share = NearestShare(start, to, other.At);
					const float gap = Dist(other.At, start + (to - start) * share);
					worst = share > 0.02f && share < 0.97f ? std::max(worst, Saturate((0.75f - gap) / 0.35f)) : worst;
				}

				odds *= 1.0f - 0.92f * worst;
			});

		if (receiver >= 0)
		{
			// Can they get there themselves?
			odds *= Squash((flight + 0.45f - ReachTime(R(receiver), to)) / 0.18f);
			odds *= R(receiver).Down() ? 0.1f : 1.0f;
		}

		const float skill = from.Kind == Role::Keeper ? 62.0f : from.Stats.Passing;
		odds *= 1.0f - std::min(0.6f, d * (lofted ? 0.010f : 0.005f) * (1.6f - skill * 0.01f) * Tune(Slider::PassError, from.Team));
		return Saturate(odds);
	}

	float MatchCore::ShotOdds(const Runner& runner, const glm::vec2& from, bool blockers) const
	{
		const glm::vec2 goal(Field.AttackX(runner.Team), 0.0f);
		const float d = Dist(from, goal);
		const float wide = Field.GoalHalfWidth / 2.1f;
		const float near = d / std::pow(wide, 0.75f);
		float odds = 0.62f * std::exp(-std::pow(near / 11.0f, 1.6f));
		odds *= Mix(0.22f, 1.0f, Saturate(std::abs(goal.x - from.x) / std::max(d, 0.1f) * 1.15f - 0.1f));
		odds *= 0.72f + 0.0042f * runner.Stats.Shooting;

		if (!blockers)
		{
			return Saturate(odds);
		}

		Each(1 - runner.Team,
			[&](const Runner& other)
			{
				if (other.Down())
				{
					odds *= other.Kind == Role::Keeper ? 2.2f : 1.0f;
					return;
				}

				if (other.Kind == Role::Keeper)
				{
					// Nobody home, or caught off the line of it.
					const float off = Dist(other.At, from + (goal - from) * NearestShare(from, goal, other.At));
					odds *= 1.0f + 0.55f * Saturate((off - 0.8f) / 2.5f);
					return;
				}

				const float share = NearestShare(from, goal, other.At);

				if (share > 0.02f && share < 0.95f)
				{
					const float gap = Dist(other.At, from + (goal - from) * share);
					odds *= 1.0f - 0.52f * Saturate(1.0f - (gap - 0.35f) / (0.5f + 1.2f * share));
				}
			});
		odds *= 1.0f - 0.30f * Saturate(1.3f - SpaceAt(runner.Team, from));
		return std::clamp(odds, 0.0f, 0.95f);
	}

	float MatchCore::Threat(int team, const glm::vec2& at) const
	{
		const glm::vec2 goal(Field.AttackX(team), 0.0f);
		const float d = Dist(at, goal) / std::pow(Field.GoalHalfWidth / 2.1f, 0.75f);
		const float chance = 0.55f * std::exp(-std::pow(d / 11.0f, 1.6f)) * Mix(0.35f, 1.0f, std::abs(goal.x - at.x) / std::max(Dist(at, goal), 0.1f));
		const float along = Saturate(0.5f + 0.5f * Pitch::Side(team) * at.x / Field.HalfLength);
		return 0.012f + 0.06f * along * along + 0.72f * chance;
	}

	float MatchCore::OffsideLine(int team) const
	{
		// In the way the team attacks: the second last opponent, the ball or the middle, whichever is farthest.
		const float side = Pitch::Side(team);
		float last = -1.0e9f;
		float second = -1.0e9f;
		Each(1 - team,
			[&](const Runner& other)
			{
				const float x = side * other.At.x;

				if (x > last)
				{
					second = last;
					last = x;
				}
				else if (x > second)
				{
					second = x;
				}
			});
		return std::max({ 0.0f, second, side * Ball.Position.x });
	}

	bool MatchCore::OffsideAt(int team, const glm::vec2& at) const { return Pitch::Side(team) * at.x > OffsideLine(team) + 0.15f; }

	glm::vec2 MatchCore::FormationSpot(const Runner& runner) const
	{
		const int team = runner.Team;
		const Side& mine = Sides[static_cast<std::size_t>(team)];
		const float side = Pitch::Side(team);

		if (runner.Kind == Role::Keeper && !runner.Upfield)
		{
			return { -side * (Field.HalfLength - 0.9f), 0.0f };
		}

		const int outfield = std::clamp(Setup.Rules.TeamSize - 1, 2, 10);
		const Place& place = Shapes[outfield - 2][std::clamp(runner.Slot - 1, 0, outfield - 1)];
		const bool dead = Now != Phase::Play;
		const bool ours = dead ? DeadTeam == team : (Owner >= 0 ? TeamOf(Owner) == team : LastTeam == team);
		const glm::vec2 ball = dead ? DeadSpot : Flat(Ball.Position);
		const float along = Saturate(0.5f + 0.5f * side * ball.x / Field.HalfLength);
		const float line = Tune(Slider::LineHeight, team);
		const float press = mine.Play.Press * Tune(Slider::Pressing, team);
		float back;
		float front;
		float wide;
		float slide;

		if (ours)
		{
			back = Mix(-0.62f, 0.05f, along) + 0.16f * (line - 1.0f) + 0.10f * (mine.Play.Risk - 0.5f);
			front = std::min(back + 0.98f + 0.12f * mine.Play.Risk, 0.80f);
			wide = (0.62f + 0.36f * mine.Play.Width) * Tune(Slider::TeamWidth, team);
			slide = 0.12f;
		}
		else
		{
			back = Mix(-0.80f, -0.28f, along) + 0.16f * (line - 1.0f) + 0.10f * (press - 0.5f);
			front = back + 0.72f + 0.12f * press;
			wide = 0.56f;
			slide = 0.38f;
		}

		// Chasing a late goal, everybody goes; holding on to one, nobody does.
		if (Half == 2 || !Setup.Rules.Halves)
		{
			const float late = SmoothStep(0.75f, 1.0f, HalfClock / HalfSeconds());
			const int behind = Score[static_cast<std::size_t>(1 - team)] - Score[static_cast<std::size_t>(team)];
			back += late * std::clamp(static_cast<float>(behind), -1.0f, 1.0f) * 0.12f;
			front += late * std::clamp(static_cast<float>(behind), -1.0f, 1.0f) * 0.08f;
		}

		const float x = Mix(back, front, place.Depth) * Field.HalfLength * side;
		const float z = std::clamp(place.Wide * std::min(wide, 0.97f) * (Field.HalfWidth - 1.2f) + ball.y * slide, -Field.HalfWidth + 1.0f, Field.HalfWidth - 1.0f);
		return { std::clamp(x, -Field.HalfLength + 1.5f, Field.HalfLength - 1.5f), z };
	}

	void MatchCore::PlanTeam(int team, float dt)
	{
		Side& side = Sides[static_cast<std::size_t>(team)];
		Runner& keeper = R(PlayerIndex(team, 0));

		// The keeper's great adventure.
		if (Now == Phase::SetPiece && DeadTeam == team && !keeper.Upfield && !TakerReady
			&& (DeadKind == Restart::Corner || (DeadKind == Restart::FreeKick && Pitch::Side(team) * DeadSpot.x > Field.HalfLength * 0.35f)) && PhaseTime < 0.1f && GoesUp(team))
		{
			keeper.Upfield = true;
			DeadWait += Setup.Fast ? 1.5f : 2.6f;
			TellAt(MatchEventKind::KeeperRush, Ground(keeper.At), keeper.Index, -1, 1.0f);
		}
		else if (keeper.Upfield && Now == Phase::Play && Owner != keeper.Index)
		{
			const bool lost = (Owner >= 0 && TeamOf(Owner) != team) || (Owner < 0 && LastTeam != team) || Pitch::Side(team) * Ball.Position.x < 0.0f;
			keeper.Upfield = !lost;
		}

		side.NextPlan -= dt;

		if (side.NextPlan > 0.0f || Now != Phase::Play)
		{
			return;
		}

		side.NextPlan = 0.12f + 0.35f * Delay(team);

		// Who gets to the ball first, and who second.
		int first = -1;
		int second = -1;
		float t1 = 1.0e9f;
		float t2 = 1.0e9f;
		Each(team,
			[&](const Runner& runner)
			{
				if ((runner.Kind == Role::Keeper && !runner.Upfield) || Owner == runner.Index || runner.Doing == Action::SuperCharge)
				{
					return;
				}

				float t = MeetTime(runner);

				if (Owner >= 0 && TeamOf(Owner) != team)
				{
					// Goal side of the ball is worth a stride.
					t += Pitch::Side(team) * (runner.At.x - Ball.Position.x) > 0.0f ? 0.45f : 0.0f;
				}

				t -= runner.Index == side.Chaser ? 0.22f : 0.0f; // Not a new one every moment.
				t -= Owner < 0 && runner.Index == PassTo ? 0.45f : 0.0f;

				if (t < t1)
				{
					second = first;
					t2 = t1;
					first = runner.Index;
					t1 = t;
				}
				else if (t < t2)
				{
					second = runner.Index;
					t2 = t;
				}
			});
		side.Chaser = first;
		side.Cover = second;
		const bool ours = Owner >= 0 ? TeamOf(Owner) == team : LastTeam == team && PassFrom >= 0;

		if (ours)
		{
			AssignAttack(team);
		}
		else
		{
			AssignDefence(team);
		}
	}

	void MatchCore::AssignDefence(int team)
	{
		Side& side = Sides[static_cast<std::size_t>(team)];
		const glm::vec2 goal(-Field.AttackX(team), 0.0f);
		const glm::vec2 ball = Flat(Ball.Position);
		const float marking = Tune(Slider::Marking, team) * Mix(0.55f, 1.0f, Skillful(team));

		Each(team,
			[&](Runner& runner)
			{
				runner.Marking = -1;
				runner.RunLeft = 0.0f;
				runner.Spot = FormationSpot(runner);
				runner.SpotSprint = false;
			});

		// The most dangerous man first; whoever is nearest takes him.
		std::array<std::pair<float, int>, MaxPerTeam> danger{};
		int count = 0;
		Each(1 - team,
			[&](const Runner& other)
			{
				if (other.Index != Owner && (other.Kind != Role::Keeper || other.Upfield))
				{
					danger[static_cast<std::size_t>(count++)] = { -Threat(1 - team, other.At) - 0.002f * std::max(0.0f, 14.0f - Dist(other.At, ball)), other.Index };
				}
			});
		std::sort(danger.begin(), danger.begin() + count);

		for (int i = 0; i < count; ++i)
		{
			const Runner& man = R(danger[static_cast<std::size_t>(i)].second);
			Runner* best = nullptr;
			float nearest = 11.0f;
			Each(team,
				[&](Runner& runner)
				{
					if (runner.Marking >= 0 || runner.Index == side.Chaser || runner.Kind == Role::Keeper || runner.Down())
					{
						return;
					}

					const float d = 0.6f * Dist(runner.At, man.At) + 0.4f * Dist(runner.Spot, man.At);

					if (d < nearest)
					{
						nearest = d;
						best = &runner;
					}
				});

			if (!best)
			{
				continue;
			}

			best->Marking = man.Index;
			const glm::vec2 home = Unit(goal - man.At);
			const glm::vec2 lane = Unit(ball - man.At);
			const float tight = std::clamp(1.0f / std::max(marking, 0.2f), 0.6f, 2.4f);
			const glm::vec2 spot = man.At + man.Velocity * 0.25f + home * (1.3f * tight) + lane * 0.6f;
			const float how = std::clamp((0.42f + 0.55f * Saturate(Threat(1 - team, man.At) * 5.0f)) * marking, 0.0f, 0.95f);
			best->Spot = glm::mix(best->Spot, spot, how);
			best->SpotSprint = Dist(best->Spot, best->At) > 3.0f;
		}

		// The second man stands between the ball and the goal, or joins the hunt.
		if (side.Cover >= 0)
		{
			Runner& cover = R(side.Cover);
			const float hunt = side.Play.Press * Tune(Slider::Pressing, team);
			const float d = Dist(ball, goal);
			const glm::vec2 behind = ball + Unit(goal - ball) * std::clamp(Mix(4.6f, 2.0f, Saturate(hunt * 0.8f)), 1.6f, std::max(1.7f, d - 1.0f));
			cover.Spot = glm::mix(cover.Spot, behind, Saturate(0.45f + 0.5f * Threat(1 - team, ball) * 5.0f));
			cover.SpotSprint = Dist(cover.Spot, cover.At) > 2.5f;
		}
	}

	void MatchCore::AssignAttack(int team)
	{
		Side& side = Sides[static_cast<std::size_t>(team)];
		const glm::vec2 ball = Flat(Ball.Position);
		const float way = Pitch::Side(team);
		const float line = OffsideLine(team);
		const bool offside = Setup.Rules.Offside;
		const float runs = Tune(Slider::RunFrequency, team) * (0.55f + 0.9f * side.Play.Risk) * side.NextPlan;
		const bool calm = Owner >= 0 && R(Owner).Free() && Pressure(R(Owner)) < 0.75f;
		int running = 0;
		Each(team, [&](const Runner& runner) { running += runner.RunLeft > 0.0f ? 1 : 0; });

		Each(team,
			[&](Runner& runner)
			{
				runner.Marking = -1;

				if (runner.Index == Owner || (runner.Kind == Role::Keeper && !runner.Upfield))
				{
					return;
				}

				runner.RunLeft -= side.NextPlan;
				const glm::vec2 home = FormationSpot(runner);

				if (runner.RunLeft > 0.0f)
				{
					if (offside && PassFrom < 0 && way * runner.At.x > line - 0.4f)
					{
						runner.RunTo.x = way * std::min(way * runner.RunTo.x, line - 0.3f); // Holds it.
					}

					runner.Spot = runner.RunTo;
					runner.SpotSprint = true;
					return;
				}

				const int outfield = std::clamp(Setup.Rules.TeamSize - 1, 2, 10);
				const float depth = Shapes[outfield - 2][std::clamp(runner.Slot - 1, 0, outfield - 1)].Depth;

				if (calm && running < 1 + outfield / 4 && depth > 0.3f && Dice.Chance(runs * 0.55f * depth))
				{
					// In behind, across the face of the last man.
					const float beyond = std::min(std::max(line, way * runner.At.x) + Dice.Range(3.0f, 7.0f), Field.HalfLength - 2.2f);
					const float across = std::clamp(runner.At.y * Dice.Range(0.1f, 0.8f) + Dice.Range(-2.5f, 2.5f), -Field.HalfWidth + 2.0f, Field.HalfWidth - 2.0f);
					runner.RunTo = { way * beyond, across };
					runner.RunLeft = Dice.Range(1.2f, 2.0f);
					runner.Spot = runner.RunTo;
					runner.SpotSprint = true;
					++running;
					return;
				}

				// The best of a handful of places round where the formation wants them.
				glm::vec2 best = home;
				float worth = -1.0e9f;

				for (int i = 0; i < 7; ++i)
				{
					glm::vec2 spot = i == 0 ? home : (i == 1 ? runner.Spot : home + glm::vec2(Dice.Range(-5.0f, 5.0f), Dice.Range(-4.5f, 4.5f)));
					spot = glm::clamp(spot, glm::vec2(-Field.HalfLength + 1.5f, -Field.HalfWidth + 1.0f), glm::vec2(Field.HalfLength - 1.8f, Field.HalfWidth - 1.0f));

					if (offside)
					{
						spot.x = way * std::min(way * spot.x, line - 0.4f);
					}

					float score = 0.30f * std::min(SpaceAt(team, spot), 4.5f) + 5.0f * Threat(team, spot) - 0.10f * Dist(spot, home) - 0.05f * Dist(spot, runner.At);
					// Seen from the ball?
					float lane = 2.0f;
					Each(1 - team,
						[&](const Runner& other)
						{
							const float share = NearestShare(ball, spot, other.At);

							if (share > 0.05f && share < 0.97f)
							{
								lane = std::min(lane, Dist(other.At, ball + (spot - ball) * share));
							}
						});
					score += 0.55f * lane;
					Each(team,
						[&](const Runner& mate)
						{
							if (mate.Index != runner.Index)
							{
								score -= 0.45f * std::max(0.0f, 3.5f - Dist(mate.At, spot));
							}
						});
					score -= 0.12f * std::max(0.0f, Dist(spot, ball) - 17.0f);
					score += i == 1 ? 0.35f : 0.0f;

					if (score > worth)
					{
						worth = score;
						best = spot;
					}
				}

				runner.Spot = best;
				runner.SpotSprint = Dist(best, runner.At) > 5.0f;
			});
	}

	Order MatchCore::Think(Runner& runner, float dt)
	{
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];

		if (runner.Kind == Role::Keeper && !runner.Upfield)
		{
			return ThinkKeeper(runner, dt);
		}

		if (Owner == runner.Index)
		{
			runner.NextThought -= dt;
			return ThinkWithBall(runner);
		}

		Order order;

		if (Owner < 0 && (side.Chaser == runner.Index || PassTo == runner.Index))
		{
			glm::vec2 meet(0.0f);
			const float t = MeetTime(runner, &meet);

			// First time, when that is worth it: the ball is about to arrive.
			if (LastTeam == runner.Team && runner.Free() && t < 0.5f && runner.NoTouch <= 0.0f)
			{
				float in = 0.0f;
				const bool can = runner.LastSkill > 0.25f && FindContact(runner, false, in);
				const glm::vec3 soon = Path.At(PathAge + in);

				if (can && glm::length(Ball.Velocity) > 5.0f && runner.LastSkill > 0.25f)
				{
					const float odds = ShotOdds(runner, runner.At, true) * (soon.y > 1.4f ? 0.75f : 1.0f);
					const float quick = 0.35f + 0.5f * side.Play.Tempo * Tune(Slider::Tempo, runner.Team);
					runner.LastSkill = std::min(runner.LastSkill, 0.0f); // One look at each ball.

					if (odds > 0.10f / std::max(Tune(Slider::ShotAppetite, runner.Team), 0.2f) && Dice.Chance(0.25f + 2.0f * odds))
					{
						PickShot(runner, runner.ShotAim, runner.ShotHeight);
						order.What = Do::Shoot;
						order.Aim = { Field.AttackX(runner.Team), runner.ShotAim };
						order.Height = runner.ShotHeight;
						order.Power = Dice.Range(0.4f, 0.8f);
						PlanKick(runner, order, true, in);
						return {};
					}

					if (Dice.Chance(quick * Skillful(runner.Team) * 0.8f))
					{
						int best = -1;
						float worth = Threat(runner.Team, runner.At) * 0.9f;
						Each(runner.Team,
							[&](const Runner& mate)
							{
								if (mate.Index == runner.Index || (mate.Kind == Role::Keeper && !mate.Upfield) || Dist(mate.At, runner.At) < 2.5f)
								{
									return;
								}

								const float value = PassOdds(runner, mate.At + mate.Velocity * 0.4f, mate.Index, 14.0f, false) * Threat(runner.Team, mate.At);

								if (value > worth)
								{
									worth = value;
									best = mate.Index;
								}
							});

						if (best >= 0)
						{
							order.What = Do::Pass;
							order.Target = best;
							order.Aim = R(best).At;
							order.Power = 0.5f;
							PlanKick(runner, order, true, in);
							return {};
						}
					}
				}
			}

			const glm::vec2 way = meet - runner.At;
			const float d = Length(way);
			order.Move = d > 0.15f ? Unit(way) * std::min(1.0f, d * 1.6f) : glm::vec2(0.0f);
			order.Sprint = d > 1.4f || LastTeam != runner.Team;
			return order;
		}

		const bool ours = Owner >= 0 ? TeamOf(Owner) == runner.Team : LastTeam == runner.Team;

		if (!ours || (Owner >= 0 && TeamOf(Owner) != runner.Team))
		{
			return ThinkDefending(runner);
		}

		const glm::vec2 way = runner.Spot - runner.At;
		const float d = Length(way);
		order.Move = d > 0.35f ? Unit(way) * std::min(1.0f, 0.25f + d * 0.35f) : glm::vec2(0.0f);
		order.Sprint = runner.SpotSprint && d > 1.5f && runner.Stamina > 0.15f;
		return order;
	}

	Order MatchCore::ThinkDefending(Runner& runner)
	{
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];
		const float dt = TickSeconds;
		const float mind = Skillful(runner.Team);
		const float anger = Tune(Slider::Aggression, runner.Team) * (0.4f + 1.2f * side.Play.Violence) * (0.5f + 0.01f * runner.Stats.Aggression);
		const glm::vec2 goal(-Field.AttackX(runner.Team), 0.0f);
		Order order;

		// Somebody close who is not looking: only in a game without a referee.

		if (Setup.Rules.Lawless && runner.Free() && runner.Hesitation <= 0.0f && runner.Index != side.Chaser)
		{
			Each(1 - runner.Team,
				[&](const Runner& other)
				{
					if (order.What == Do::Nothing && other.Index != Owner && !other.Down() && other.Safe <= 0.0f && other.Kind != Role::Keeper && Dist(other.At, runner.At) < 1.9f
						&& Dice.Chance(anger * 0.15f * dt))
					{
						order.What = Do::Hit;
						order.Target = other.Index;
					}
				});

			if (order.What != Do::Nothing)
			{
				return order;
			}
		}

		if (Owner < 0 || (side.Chaser != runner.Index && !(side.Cover == runner.Index && (side.CallPress || side.Play.Press * Tune(Slider::Pressing, runner.Team) > 0.85f))))
		{
			const glm::vec2 way = runner.Spot - runner.At;
			const float d = Length(way);
			order.Move = d > 0.3f ? Unit(way) * std::min(1.0f, 0.3f + d * 0.4f) : glm::vec2(0.0f);
			order.Sprint = runner.SpotSprint && d > 1.2f;
			order.Close = d < 1.5f;
			return order;
		}

		// On the ball.
		const Runner& man = R(Owner);
		const glm::vec2 ball = Flat(Ball.Position);
		const float gap = Dist(ball, runner.At);

		if (man.Doing == Action::KeeperHold || man.Doing == Action::ThrowIn)
		{
			const glm::vec2 way = FormationSpot(runner) - runner.At;
			order.Move = Length(way) > 0.5f ? Unit(way) * 0.8f : glm::vec2(0.0f);
			return order;
		}

		const glm::vec2 home = Unit(goal - man.At);
		const float danger = Threat(1 - runner.Team, man.At);
		const float press = side.Play.Press * Tune(Slider::Pressing, runner.Team);
		// Shows the outside until it is time to bite.
		const bool goalSide = glm::dot(runner.At - man.At, home) > 0.2f;
		const float lead = std::min(0.45f, gap / 9.0f) * Mix(0.4f, 1.0f, mind);
		const float stand = goalSide ? Mix(1.5f, 0.5f, Saturate(0.35f + press * 0.5f + danger * 2.0f)) : 0.6f;
		// Whoever stands still with it is not shown outside: that is waited for once, then the ball is gone in for.
		const bool still = man.Kind != Role::Keeper && Length(man.Velocity) < 0.8f && gap < 3.2f;
		const glm::vec2 to = still ? ball - runner.At : man.At + man.Velocity * lead + home * stand - runner.At;
		const float d = Length(to);
		order.Move = d > 0.1f ? Unit(to) * std::min(1.0f, d * 1.8f) : glm::vec2(0.0f);
		order.Sprint = d > 1.6f || !goalSide;
		order.Close = goalSide && gap < 2.4f && d < 1.4f;

		if (!runner.Free() || runner.Hesitation > 0.0f)
		{
			return order;
		}

		const bool dodging = man.Doing == Action::Skill;
		const float eager = Mix(0.55f, 1.5f, mind) * (0.6f + 0.5f * press) * (man.Doing == Action::ChargeShot ? 2.0f : 1.0f) * (0.75f + danger) * (dodging ? Mix(0.9f, 0.35f, mind) : 1.0f);

		if (gap < 1.45f)
		{
			// A hit takes the man, a tackle the ball.
			if (Dice.Chance(anger * (Setup.Rules.Lawless ? 1.0f : 0.14f) * 0.42f * eager * dt))
			{
				order.What = Do::Hit;
				order.Target = Owner;
			}
			else if (Dice.Chance(1.7f * eager * dt))
			{
				order.What = Do::Tackle;
				order.Target = Owner;
			}
		}
		else if (gap < 2.7f && (!goalSide || still || danger > 0.12f) && man.Doing != Action::Skill)
		{
			// Only with the ball to be got, and nobody else in the way of the legs.
			const glm::vec2 meet = ball + man.Velocity * 0.25f;
			bool clear = Setup.Rules.Lawless || glm::dot(HeadingVector(man.Heading), Unit(meet - runner.At)) < 0.75f;
			Everyone(
				[&](const Runner& other)
				{
					const float share = NearestShare(runner.At, meet, other.At);
					clear = clear && (other.Index == runner.Index || other.Index == man.Index || share <= 0.05f || Dist(runner.At + (meet - runner.At) * share, other.At) > 0.8f);
				});

			if (clear && Dice.Chance((0.5f + 0.5f * anger) * eager * 0.55f * dt))
			{
				order.What = Do::Slide;
				order.Aim = ball + man.Velocity * 0.25f - runner.At;
			}
		}

		return order;
	}

	void MatchCore::PickShot(Runner& runner, float& aim, float& height)
	{
		const float mind = Saturate(Skillful(runner.Team) * Tune(Slider::Decisions, runner.Team));
		const Runner& keeper = R(PlayerIndex(1 - runner.Team, 0));
		const glm::vec2 goal(Field.AttackX(runner.Team), 0.0f);
		const float post = Field.GoalHalfWidth - 0.32f;
		float worth = -1.0e9f;

		for (int i = 0; i < 7; ++i)
		{
			const float z = Mix(-post, post, static_cast<float>(i) / 6.0f);
			const glm::vec2 to(goal.x, z);
			const float share = NearestShare(runner.At, to, keeper.At);
			const float gap = keeper.Playing() && !keeper.Down() ? Dist(keeper.At + keeper.Velocity * 0.12f, runner.At + (to - runner.At) * share) : 3.0f;
			float score = std::min(gap, 2.4f) - 0.25f * std::abs(z) / post + Dice.Bell() * Mix(1.1f, 0.18f, mind);
			Each(1 - runner.Team,
				[&](const Runner& other)
				{
					if (other.Kind != Role::Keeper && !other.Down())
					{
						const float s = NearestShare(runner.At, to, other.At);
						score -= s > 0.03f && s < 0.9f ? std::max(0.0f, 0.9f - Dist(other.At, runner.At + (to - runner.At) * s)) * 1.2f : 0.0f;
					}
				});

			if (score > worth)
			{
				worth = score;
				aim = z;
			}
		}

		const float top = std::max(0.5f, Field.GoalHeight - 0.35f);
		height = Dice.Chance(0.55f) ? Dice.Range(0.15f, 0.45f) : Mix(top * 0.55f, top, Dice.Range(0.2f, 0.5f + 0.5f * mind));
	}

	Order MatchCore::ThinkWithBall(Runner& runner)
	{
		if (!runner.Free())
		{
			return {};
		}

		if (runner.Doing == Action::ChargeShot)
		{
			Order order;
			order.Move = Unit(glm::vec2(Field.AttackX(runner.Team), 0.0f) - runner.At) * 0.5f;
			order.Aim = { Field.AttackX(runner.Team), runner.ShotAim };
			order.Height = runner.ShotHeight;
			order.Power = runner.Charge;
			const float near = SpaceAt(runner.Team, runner.At);
			const bool super = runner.WantsSuper && SuperReady(runner) && near > 0.72f;
			const bool go = !super && (runner.Charge >= runner.ShotPower || near < 1.0f);

			// Sells it instead.
			if (go && near < 1.9f && near > 0.8f && runner.Intent.Move1 == SkillMove::FakeShot)
			{
				order.What = Do::Skill;
				order.Move1 = SkillMove::FakeShot;
				order.Aim.x = Dice.Chance(0.5f) ? 1.0f : -1.0f;
				runner.Intent = {};
				runner.NextThought = 0.5f;
				return order;
			}

			order.What = go ? (runner.Intent.What == Do::Finesse ? Do::Finesse : Do::Shoot) : Do::BeginShot;
			return order;
		}

		if (runner.NextThought <= 0.0f)
		{
			Decide(runner);
			const Side& side = Sides[static_cast<std::size_t>(runner.Team)];
			const float tempo = std::max(0.2f, (0.6f + 0.8f * side.Play.Tempo) * Tune(Slider::Tempo, runner.Team));
			runner.NextThought = std::clamp((0.12f + 0.95f * Delay(runner.Team)) / tempo, 0.06f, 1.2f);
		}

		Order order = runner.Intent;

		if (order.What == Do::Shoot || order.What == Do::Finesse)
		{
			order.What = Do::BeginShot;
		}
		else if (order.What != Do::Nothing)
		{
			runner.Intent.What = Do::Nothing; // Once.
		}

		// Round whoever is in the way: the ball would not go through them.
		if (Length(order.Move) > 0.2f)
		{
			const glm::vec2 way = Unit(order.Move);
			glm::vec2 round(0.0f);
			Each(1 - runner.Team,
				[&](const Runner& other)
				{
					const glm::vec2 to = other.At + (other.Velocity - runner.Velocity) * 0.18f - runner.At;
					const float d = Length(to);

					if (d < 2.6f && !other.Down() && glm::dot(to, way) > -0.2f)
					{
						const float side = Cross(way, to) > 0.0f ? -1.0f : 1.0f;
						const float close = 1.0f - d / 2.6f;
						round += (glm::vec2(-way.y, way.x) * side - Unit(to) * 0.4f) * close * Mix(0.6f, 1.7f, Skillful(runner.Team));
					}
				});
			order.Move = Unit(way + round, way) * Length(order.Move);
			order.Close = order.Close || Length(round) > 0.75f;
		}

		return order;
	}

	void MatchCore::Decide(Runner& runner)
	{
		const int team = runner.Team;
		const Side& side = Sides[static_cast<std::size_t>(team)];
		const float mind = Saturate(Skillful(team) * Tune(Slider::Decisions, team));
		const float way = Pitch::Side(team);
		const glm::vec2 goal(Field.AttackX(team), 0.0f);
		const float here = Threat(team, runner.At);
		const float close = SpaceAt(team, runner.At);
		const float pressed = Pressure(runner);
		const float loss = 0.30f * Threat(1 - team, runner.At); // What giving it away here costs.
		const float noise = Mix(0.55f, 0.07f, mind);
		const auto shake = [&](float value) { return value * (1.0f + noise * Dice.Bell()) + 0.02f * noise * Dice.Bell(); };
		Order best;
		float worth = -1.0e9f;
		const auto offer = [&](float value, const Order& order)
		{
			if (value > worth)
			{
				worth = value;
				best = order;
			}
		};

		// Run with it: eight ways, how far is it clear and what is there?
		for (int i = 0; i < 9; ++i)
		{
			const float turn = (static_cast<float>(i) - 4.0f) * 0.55f;
			const glm::vec2 to = HeadingVector(HeadingOf(goal - runner.At) + turn);
			const glm::vec2 ahead = runner.At + to * 3.6f;

			if (std::abs(ahead.x) > Field.HalfLength - 0.7f || std::abs(ahead.y) > Field.HalfWidth - 0.5f)
			{
				continue;
			}

			float clear = 1.0f;
			Each(1 - team,
				[&](const Runner& other)
				{
					if (other.Down() || other.Hesitation > 0.4f)
					{
						return;
					}

					const float share = NearestShare(runner.At, ahead, other.At + other.Velocity * 0.25f);
					const float gap = Dist(other.At + other.Velocity * 0.25f, runner.At + (ahead - runner.At) * share);
					const float facing = glm::dot(other.At - runner.At, to) > -0.4f ? 1.0f : 0.35f;
					clear *= 1.0f - 0.75f * facing * Saturate((2.1f - gap) / 1.8f);
				});
			const float keep = Mix(0.45f, 0.96f, clear) * (0.86f + 0.0014f * runner.Stats.Technique);
			// Turning back is not going anywhere.
			const float turnCost = 0.004f * std::abs(WrapAngle(HeadingOf(to) - runner.Heading));
			Order order;
			order.Move = to;
			order.Sprint = clear > 0.7f && runner.Stamina > 0.2f;
			order.Close = clear < 0.45f;
			offer(shake(keep * Threat(team, ahead) * 1.12f - (1.0f - keep) * loss - turnCost), order);
		}

		// Shoot.
		const float d = Dist(runner.At, goal);

		if (way * runner.At.x > -Field.HalfLength * 0.1f || d < 20.0f)
		{
			const float odds = ShotOdds(runner, runner.At, true);
			const float far = SmoothStep(9.0f, 17.0f, d);
			const float taste = Tune(Slider::ShotAppetite, team) * Mix(1.0f, (0.35f + 1.1f * side.Play.LongShots) * Tune(Slider::LongShots, team), far);
			const bool super = SuperReady(runner) && close > 1.2f && d < Field.HalfLength * 1.05f;
			const float value = super ? 0.55f : odds * 1.05f * taste * (runner.HotFoot > 0.0f ? 1.3f : 1.0f) * (1.0f + 0.35f * Heat);
			Order order;
			order.What = Do::Shoot;

			if (const float v = shake(value); v > worth)
			{
				PickShot(runner, runner.ShotAim, runner.ShotHeight);
				const Runner& keeper = R(PlayerIndex(1 - team, 0));
				const float out = std::abs(keeper.At.x - goal.x);

				if (!super && out > 3.4f && d > 7.0f && d < 22.0f && Dice.Chance(0.6f * mind + 0.1f) && std::abs(keeper.At.y) < 4.0f)
				{
					order.What = Do::ChipShot;
					order.Height = Field.GoalHeight * 0.5f;
					order.Aim = { goal.x, runner.ShotAim * 0.6f };
					order.Power = 0.5f;
				}
				else
				{
					order.What = Dice.Chance(0.12f + 0.35f * side.Play.Flair) && d > 6.0f && d < 16.0f && pressed < 0.8f ? Do::Finesse : Do::Shoot;
					order.Aim = { goal.x, runner.ShotAim };
					order.Height = runner.ShotHeight;
					order.Move = Unit(goal - runner.At) * 0.4f;
					runner.ShotPower = std::clamp(Mix(0.35f, 0.75f, SmoothStep(5.0f, 16.0f, d)) + Dice.Range(-0.15f, 0.15f) - 0.35f * pressed, 0.05f, 0.95f);
					runner.WantsSuper = super;
					order.Move1 = pressed > 0.3f && Dice.Chance(0.25f * side.Play.Flair * Tune(Slider::SkillUse, team)) ? SkillMove::FakeShot : SkillMove::None;
				}

				offer(v, order);
			}
		}

		// Give it to somebody.
		const float hurry = 1.0f + 0.25f * (side.Play.Tempo * Tune(Slider::Tempo, team) - 0.5f) + 0.12f * Heat;
		Each(team,
			[&](const Runner& mate)
			{
				if (mate.Index == runner.Index || mate.Down())
				{
					return;
				}

				if (mate.Kind == Role::Keeper && !mate.Upfield)
				{
					// The way out when there is no other.
					if (pressed > 0.7f && way * runner.At.x < 0.0f)
					{
						const float odds = PassOdds(runner, mate.At, mate.Index, 11.0f, false);
						Order order;
						order.What = Do::Pass;
						order.Target = mate.Index;
						order.Aim = mate.At;
						offer(shake(odds * 0.02f - (1.0f - odds) * 0.35f), order);
					}

					return;
				}

				const float away = Dist(mate.At, runner.At);

				if (away < 2.2f || (Setup.Rules.Offside && OffsideAt(team, mate.At)))
				{
					return;
				}

				Order order;
				order.Target = mate.Index;
				const float near = SpaceAt(team, mate.At);
				// Full of it and in the right half: find the captain.
				const float star = mate.Kind == Role::Captain && Setup.Rules.SuperStrikesOn() && side.Hype >= 1.0f && way * mate.At.x > 0.0f ? 0.10f : 0.0f;
				const float open = Mix(0.72f, 1.05f, Saturate((near - 0.8f) / 2.5f));
				const glm::vec2 meet = mate.At + mate.Velocity * std::min(0.9f, away / 13.0f);

				if (away < 24.0f)
				{
					const float odds = PassOdds(runner, meet, mate.Index, 13.0f, false);
					order.What = Do::Pass;
					order.Aim = meet;
					order.Power = Saturate(0.3f + 0.5f * (1.0f - Saturate(near / 4.0f)));
					offer(shake((odds * (Threat(team, meet) + star) * open * hurry - (1.0f - odds) * loss)), order);
				}

				// Into the space in front of a runner.
				if (way * mate.Velocity.x > 2.2f || mate.RunLeft > 0.0f)
				{
					const glm::vec2 gap = glm::clamp(mate.At + Unit(mate.Velocity, { way, 0.0f }) * std::clamp(away * 0.42f, 3.0f, 7.5f), glm::vec2(-Field.HalfLength + 1.5f, -Field.HalfWidth + 1.0f),
						glm::vec2(Field.HalfLength - 1.5f, Field.HalfWidth - 1.0f));
					const float odds = PassOdds(runner, gap, mate.Index, 12.0f, false);
					order.What = Do::Through;
					order.Aim = gap;
					order.Power = 0.5f;
					offer(shake((odds * Threat(team, gap) * (0.95f + 0.25f * side.Play.Directness) * hurry - (1.0f - odds) * loss * 0.8f)), order);
				}

				if (away > 8.0f)
				{
					const float odds = PassOdds(runner, meet, mate.Index, 14.0f, true) * 0.80f;
					order.What = Do::Lob;
					order.Aim = meet;
					order.Power = 0.5f;
					offer(shake((odds * Threat(team, meet) * open * (0.80f + 0.35f * side.Play.Directness) - (1.0f - odds) * loss * 0.7f)), order);
				}
			});

		// Show off: a man right in front, and the feet for it.
		if (runner.LastSkill > 0.9f && runner.Doing != Action::KeeperHold)
		{
			int front = -1;
			float nearest = 2.7f;
			const glm::vec2 facing = HeadingVector(runner.Heading);
			Each(1 - team,
				[&](const Runner& other)
				{
					const glm::vec2 to = other.At - runner.At;

					if (const float l = Length(to); l < nearest && !other.Down() && glm::dot(Unit(to), facing) > 0.1f)
					{
						nearest = l;
						front = other.Index;
					}
				});

			const float taste = Tune(Slider::SkillUse, team) * (0.35f + 1.1f * side.Play.Flair) * (0.3f + 0.009f * runner.Stats.Technique);

			if (front >= 0 && Dice.Chance(std::min(0.9f, 0.42f * taste)))
			{
				const Runner& man = R(front);
				const float side2 = Cross(facing, man.At - runner.At) > 0.0f ? -1.0f : 1.0f;
				const float wall = Field.HalfWidth - std::abs(runner.At.y);
				Order order;
				order.What = Do::Skill;
				order.Aim.x = side2;
				const float technique = runner.Stats.Technique + Dice.Range(-15.0f, 15.0f);

				if (man.Doing == Action::SlideTackle)
				{
					order.Move1 = SkillMove::Scoop;
				}
				else if (Field.Walls && wall < 2.2f && Dice.Chance(0.6f) && std::abs(facing.x) > 0.7f)
				{
					order.Move1 = SkillMove::WallPop;
				}
				else
				{
					constexpr SkillMove easy[] = { SkillMove::StepOver, SkillMove::BodyFeint, SkillMove::BallRoll, SkillMove::DragBack };
					constexpr SkillMove fair[] = { SkillMove::Roulette, SkillMove::HeelToHeel, SkillMove::HeelFlick, SkillMove::StepOver, SkillMove::Nutmeg };
					constexpr SkillMove hard[] = { SkillMove::Rainbow, SkillMove::ElasticoOut, SkillMove::Roulette, SkillMove::Nutmeg, SkillMove::SombreroFlick };
					order.Move1 = technique > 82.0f ? hard[Dice.Below(5)] : (technique > 62.0f ? fair[Dice.Below(5)] : easy[Dice.Below(4)]);
				}

				offer(shake(here * 1.25f + 0.03f * taste), order);
			}
		}

		// Anywhere but here.
		if (pressed > 0.75f && way * runner.At.x < -Field.HalfLength * 0.45f)
		{
			Order order;
			order.What = Do::Clear;
			order.Aim = { way * Dice.Range(0.1f, 0.6f) * Field.HalfLength, Dice.Range(-0.7f, 0.7f) * Field.HalfWidth };
			order.Power = 0.8f;
			offer(shake(0.016f - 0.25f * loss), order);
		}

		runner.Intent = best;
	}

} // namespace SuperStrikers
