#include "Sim/MatchCore.h"

// The arena: the same football with fewer people, set up again and again. The clock stands still
// and nobody kicks off; whoever runs the training says when an attempt is over.
namespace SuperStrikers
{

	void MatchCore::BeginDrill(const Drill& drill)
	{
		Drilling = true;
		const int most = Setup.Rules.TeamSize - 1;
		const std::array<int, 2> wanted = { 1 + std::clamp(drill.Helpers, drill.Cross ? 1 : 0, std::max(0, most - 1)), std::clamp(drill.Defenders, 0, most) };

		for (Runner& runner : Runners)
		{
			if (runner.Slot >= Setup.Rules.TeamSize)
			{
				continue;
			}

			// Their own keeper has the day off.
			const bool plays = runner.Slot == 0 ? runner.Team == 1 : runner.Slot <= wanted[static_cast<std::size_t>(runner.Team)];
			runner.Withdrawn = runner.OnBench = !plays;
			runner.SentOff = false;
			runner.Bin = 0.0f;
			runner.Yellows = 0;
			runner.Stamina = runner.Freshness = 1.0f;
		}

		PlaceForKickOff(0);
		DeadKind = Restart::None;
		Taker = -1;
		AssistFrom = AssistTo = -1;
		const float side = Pitch::Side(0);
		const float goal = Field.AttackX(0);
		const glm::vec2 room(Field.HalfLength - 1.0f, Field.HalfWidth - 1.0f);
		const auto put = [&](Runner& runner, const glm::vec2& at, const glm::vec2& look)
		{
			runner.At = glm::clamp(at, -room, room);
			runner.Velocity = { 0.0f, 0.0f };
			runner.Heading = HeadingOf(look - runner.At);
			runner.NoTouch = 0.0f;
			runner.NextThought = Dice.Range(0.1f, 0.4f);
		};
		const glm::vec2 mouth(goal, 0.0f);
		Runner& captain = R(PlayerIndex(0, 1));
		put(captain, drill.Start, mouth);
		put(R(PlayerIndex(1, 0)), mouth - glm::vec2(side * 0.9f, 0.0f), drill.Start);

		for (int slot = 2; slot <= wanted[0]; ++slot)
		{
			// Either side of the captain, a little ahead.
			const float across = (slot % 2 == 0 ? 1.0f : -1.0f) * (3.6f + 1.6f * static_cast<float>(slot / 2));
			put(R(PlayerIndex(0, slot)), drill.Start + glm::vec2(side * 1.5f, across), mouth);
		}

		for (int slot = 1; slot <= wanted[1]; ++slot)
		{
			// Between the ball and the goal, spread out.
			const float share = 0.35f + 0.4f * static_cast<float>(slot) / static_cast<float>(wanted[1] + 1);
			const float across = (static_cast<float>(slot) - 0.5f * static_cast<float>(wanted[1] + 1)) * 3.1f + Dice.Range(-0.8f, 0.8f);
			put(R(PlayerIndex(1, slot)), glm::mix(drill.Start, mouth, share) + glm::vec2(0.0f, across), drill.Start);
		}

		for (Side& mine : Sides)
		{
			mine.Controlled = -1;
			mine.Hype = Setup.Rules.SuperStrikesOn() && &mine == &Sides[0] ? 1.0f : 0.0f;
			mine.HypeTold = true;
			mine.Ability = &mine == &Sides[0] ? 1.0f : 0.0f;
		}

		if (drill.Penalty)
		{
			const int team = 0;
			Dead(Restart::Penalty, team, { goal - side * Field.SpotDistance, 0.0f });
			Taker = captain.Index;
			captain.At = SetPieceSpot(captain);
			return;
		}

		Enter(Phase::Play);

		if (drill.Cross)
		{
			// From the wing, for the captain to run on to.
			Runner& wing = R(PlayerIndex(0, 2));
			const float across = drill.Start.y > 0.0f ? -1.0f : 1.0f;
			const glm::vec2 from(goal - side * Dice.Range(3.5f, 7.0f), across * (Field.HalfWidth - 1.8f));
			const glm::vec2 to(goal - side * Dice.Range(3.4f, 5.2f), across * Dice.Range(-1.8f, 0.6f));
			put(wing, from, to);
			Ball.Position = Ground(wing.At + HeadingVector(wing.Heading) * 0.45f, Ball.Radius);
			Own(wing, false);
			Order order;
			order.What = Do::Lob;
			order.Target = captain.Index;
			order.Aim = to;
			order.Power = 0.55f;
			PlanKick(wing, order, false);
			return;
		}

		Ball.Position = Ground(captain.At + HeadingVector(captain.Heading) * 0.45f, Ball.Radius);
		Own(captain, false);
	}

	void Match::BeginDrill(const Drill& drill)
	{
		core->BeginDrill(drill);
		core->Publish();
	}

} // namespace SuperStrikers
