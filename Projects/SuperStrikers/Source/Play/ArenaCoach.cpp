#include "Play/ArenaCoach.h"

namespace SuperStrikers
{

	namespace
	{

		constexpr float ReturnSeconds = 7.0f; // For the keeper's throw to get back, before the drill is set up again.

	} // namespace

	float ArenaCoach::Dice(float low, float high)
	{
		state = state * 1664525u + 1013904223u;
		return low + (high - low) * static_cast<float>((state >> 8) & 0xffffu) / 65535.0f;
	}

	void ArenaCoach::Begin(Match& match, ArenaDrill what, int bestSoFar, std::uint32_t seed)
	{
		drill = what;
		best = bestSoFar;
		attempts = goals = streak = 0;
		verdict.clear();
		age = 1000.0f;
		state = seed | 1u;
		Next(match);
	}

	void ArenaCoach::Next(Match& match)
	{
		const Pitch& field = match.Field();
		Drill next;
		// Harder the longer the streak: farther out, wider, more in the way.
		const float hard = Saturate(static_cast<float>(streak) / 8.0f);
		const float out = Dice(9.0f, 13.0f) + 4.0f * hard;
		next.Start = { std::max(-field.HalfLength * 0.3f, field.HalfLength - out), Dice(-1.0f, 1.0f) * field.HalfWidth * (0.35f + 0.3f * hard) };

		switch (drill)
		{
		case ArenaDrill::Shooting:
			break;
		case ArenaDrill::Defenders:
			next.Helpers = 1;
			next.Defenders = 1 + std::min(2, streak / 3);
			next.Start.x -= 3.0f;
			break;
		case ArenaDrill::Crosses:
			next.Cross = true;
			next.Helpers = 1;
			next.Defenders = std::min(2, streak / 3);
			next.Start = { field.HalfLength - Dice(8.0f, 10.5f), Dice(-1.0f, 1.0f) > 0.0f ? 3.0f : -3.0f };
			break;
		case ArenaDrill::Penalties:
			next.Penalty = true;
			break;
		}

		match.BeginDrill(next);
		lost = wait = back = 0.0f;
		struck = -1.0f;
	}

	void ArenaCoach::End(const char* how, bool goal, float pause)
	{
		if (wait > 0.0f)
		{
			return;
		}

		++attempts;
		goals += goal ? 1 : 0;
		streak = goal ? streak + 1 : 0;
		best = std::max(best, streak);
		verdict = how;
		age = 0.0f;
		wait = pause;
	}

	// Counted, but play goes on: the keeper throws it back and the next attempt starts with that ball.
	void ArenaCoach::Saved()
	{
		End("SAVED", false, 0.0f);
		back = ReturnSeconds;
		lost = 0.0f;
		struck = -1.0f;
	}

	void ArenaCoach::Tick(Match& match, const std::vector<MatchEvent>& events)
	{
		age += TickSeconds;

		if (wait > 0.0f)
		{
			wait -= TickSeconds;

			if (wait <= 0.0f)
			{
				Next(match);
			}

			return;
		}

		bool saved = false;

		for (const MatchEvent& event : events)
		{
			switch (event.Kind)
			{
			case MatchEventKind::Goal:
			case MatchEventKind::OwnGoal:
				if (event.Team == 0)
				{
					End("GOAL", true, 2.2f);
				}
				else
				{
					End("LOST IT", false, 1.4f);
				}

				return;
			case MatchEventKind::OutOfPlay:
				End("WIDE", false, 1.2f);
				return;
			case MatchEventKind::Shot:
			case MatchEventKind::SuperStrike:
				struck = event.Team == 0 || TeamOf(std::max<int>(event.Player, 0)) == 0 ? 0.0f : struck;
				break;
			case MatchEventKind::Save:
				saved = true;
				break;
			default:
				break;
			}
		}

		const MatchSnapshot& view = match.View();
		const int owner = view.Ball.Owner;
		struck += struck >= 0.0f ? TickSeconds : 0.0f;

		if (back > 0.0f)
		{
			// On its way back.
			back -= TickSeconds;

			if (owner >= 0 && TeamOf(owner) == 0)
			{
				back = 0.0f;
			}
			else if (back <= 0.0f || (owner >= 0 && SlotOf(owner) != 0))
			{
				Next(match);
			}

			return;
		}

		if (owner >= 0 && TeamOf(owner) == 1)
		{
			// The keeper holding it is the end at once; a defender must get away with it.
			lost += SlotOf(owner) == 0 ? 1.0f : TickSeconds;

			if (lost > 0.45f)
			{
				if (SlotOf(owner) == 0 && drill != ArenaDrill::Penalties)
				{
					Saved();
				}
				else
				{
					End(SlotOf(owner) == 0 ? "SAVED" : "LOST IT", false, 1.3f);
				}

				return;
			}
		}
		else if (owner >= 0)
		{
			lost = 0.0f;
		}

		// One kick is all there is to a penalty.
		if (drill == ArenaDrill::Penalties && struck > 0.2f && (saved || struck > 2.2f))
		{
			End(saved ? "SAVED" : "WIDE", false, 1.3f);
			return;
		}

		// Whatever else stops play (a foul, a restart the drill never asked for).
		if (drill != ArenaDrill::Penalties && view.Now == Phase::SetPiece)
		{
			End("DEAD BALL", false, 1.2f);
		}
	}

} // namespace SuperStrikers
