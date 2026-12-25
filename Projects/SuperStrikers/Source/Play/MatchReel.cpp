#include "Play/MatchReel.h"

#include <cmath>

namespace SuperStrikers
{

	namespace
	{

		constexpr float Leap = 1.6f; // Metres in a tick: nobody runs that fast, somebody put them there.

	} // namespace

	bool IsCut(const MatchSnapshot& a, const MatchSnapshot& b)
	{
		return b.Tick < a.Tick || b.Tick > a.Tick + 1 || b.Cuts != a.Cuts;
	}

	MatchSnapshot Blend(const MatchSnapshot& a, const MatchSnapshot& b, float t)
	{
		MatchSnapshot out = b;

		if (t >= 1.0f || IsCut(a, b))
		{
			return out;
		}

		t = std::max(t, 0.0f);

		for (std::size_t i = 0; i < out.Players.size(); ++i)
		{
			const PlayerView& was = a.Players[i];
			PlayerView& is = out.Players[i];

			if (glm::distance(was.Position, is.Position) > Leap)
			{
				continue;
			}

			is.Position = glm::mix(was.Position, is.Position, t);
			is.Velocity = glm::mix(was.Velocity, is.Velocity, t);
			is.Heading = WrapAngle(was.Heading + WrapAngle(is.Heading - was.Heading) * t);
			is.Lean = Mix(was.Lean, is.Lean, t);
			is.Charge = is.Charge > was.Charge ? Mix(was.Charge, is.Charge, t) : is.Charge;

			if (was.Doing == is.Doing && was.Variant == is.Variant && is.ActionTime >= was.ActionTime)
			{
				is.ActionTime = Mix(was.ActionTime, is.ActionTime, t);
			}
			else
			{
				is.ActionTime *= t; // It has only just begun.
			}
		}

		if (glm::distance(a.Ball.Position, b.Ball.Position) < Leap)
		{
			out.Ball.Position = glm::mix(a.Ball.Position, b.Ball.Position, t);
			out.Ball.Velocity = glm::mix(a.Ball.Velocity, b.Ball.Velocity, t);
			out.Ball.Heat = Mix(a.Ball.Heat, b.Ball.Heat, t);
		}

		if (a.Super.On && b.Super.On && a.Super.Stage == b.Super.Stage)
		{
			out.Super.Needle = Mix(a.Super.Needle, b.Super.Needle, t);
		}

		for (std::size_t i = 0; i < out.HazardCount && i < a.HazardCount; ++i)
		{
			const HazardView& was = a.Hazards[i];
			HazardView& is = out.Hazards[i];

			// The same one, if the list has not moved up.
			if (was.Kind == is.Kind && was.Team == is.Team && is.Age >= was.Age && is.Age - was.Age < 0.1f && glm::distance(was.Position, is.Position) < Leap)
			{
				is.Position = glm::mix(was.Position, is.Position, t);
				is.Radius = Mix(was.Radius, is.Radius, t);
				is.Age = Mix(was.Age, is.Age, t);
				is.Heading = WrapAngle(was.Heading + WrapAngle(is.Heading - was.Heading) * t);
			}
		}

		out.PhaseTime = b.PhaseTime >= a.PhaseTime ? Mix(a.PhaseTime, b.PhaseTime, t) : b.PhaseTime;
		out.Wind = glm::mix(a.Wind, b.Wind, t);
		return out;
	}

	void MatchReel::Clear() { next = count = 0; }

	void MatchReel::Add(const MatchSnapshot& snapshot)
	{
		if (ring.empty())
		{
			ring.resize(Seconds * 60);
		}

		// Another match, or the same one from the start.
		if (count > 0 && snapshot.Tick != Last() + 1)
		{
			Clear();
		}

		ring[next] = snapshot;
		next = (next + 1) % ring.size();
		count = std::min(count + 1, ring.size());
	}

	const MatchSnapshot& MatchReel::Of(std::uint32_t tick) const
	{
		const std::uint32_t back = Last() - std::clamp(tick, First(), Last());
		return ring[(next + ring.size() - 1 - back) % ring.size()];
	}

	std::uint32_t MatchReel::Last() const { return count == 0 ? 0 : ring[(next + ring.size() - 1) % ring.size()].Tick; }

	std::uint32_t MatchReel::First() const { return count == 0 ? 0 : Last() - static_cast<std::uint32_t>(count - 1); }

	MatchSnapshot MatchReel::At(double tick) const
	{
		if (count == 0)
		{
			return {};
		}

		const double at = std::clamp(tick, static_cast<double>(First()), static_cast<double>(Last()));
		const auto whole = static_cast<std::uint32_t>(at);
		const float share = static_cast<float>(at - static_cast<double>(whole));
		return share <= 0.0f ? Of(whole) : Blend(Of(whole), Of(whole + 1), share);
	}

} // namespace SuperStrikers
