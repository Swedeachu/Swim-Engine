#include "Racing/RaceRumble.h"

#include "Engine/Input/InputSystem.h"

#include <algorithm>
#include <cmath>

namespace TakedownRush
{

	void RaceRumble::OnEvent(Swim::Input::InputSystem& input, const RaceEvent& event, int player, const RaceCar& me)
	{
		const bool mine = event.Car == player;

		if (!mine && event.Other != player)
		{
			return;
		}

		switch (event.Kind)
		{
		case RaceEventKind::Wrecked:
			if (mine)
			{
				const float hard = std::clamp(glm::length(me.PreStepVelocity) / 60.0f, 0.4f, 1.0f);
				input.Rumble(hard, 0.8f * hard, 0.45f + 0.35f * hard);
			}

			break;
		case RaceEventKind::Takedown:
			if (mine)
			{
				input.Rumble(0.8f, 0.6f, 0.4f);
			}

			break;
		case RaceEventKind::CrashBreaker:
			input.Rumble(1.0f, 1.0f, 0.9f);
			break;
		case RaceEventKind::TrafficCheck:
			input.Rumble(0.5f, 0.4f, 0.22f);
			break;
		case RaceEventKind::Shunt:
			input.Rumble(0.35f, 0.3f, 0.18f);
			break;
		case RaceEventKind::Impact:
			input.Rumble(0.15f + 0.6f * event.Value, 0.15f + 0.4f * event.Value, 0.12f + 0.2f * event.Value);
			break;
		default:
			break;
		}
	}

	void RaceRumble::Update(Swim::Input::InputSystem& input, const RaceCar& me, float dt)
	{
		const float offFor = boostOff;
		boostOff = me.Boosting ? 0.0f : boostOff + dt;

		if (me.Boosting && !boosting && offFor > 0.6f)
		{
			input.Rumble(0.3f, 0.5f, 0.3f);
		}

		boosting = me.Boosting;

		if (me.Grounded && !grounded && !me.Wrecked && me.LastAirTime > 0.25f)
		{
			const float hard = std::clamp(me.LastAirTime / 1.6f, 0.25f, 1.0f);
			input.Rumble(0.8f * hard, 0.4f * hard, 0.18f + 0.15f * hard);
		}

		grounded = me.Grounded;
		next -= dt;

		if (next > 0.0f || me.Wrecked || !me.Grounded)
		{
			return;
		}

		const float slide = me.Drifting ? std::clamp((std::abs(me.SlipAngle) - 0.25f) * 1.5f, 0.0f, 1.0f) * std::clamp(me.Speed() / 40.0f, 0.0f, 1.0f) : 0.0f;
		const float low = 0.16f * me.Scrape;
		const float high = std::max(0.28f * me.Scrape, 0.14f * slide);

		if (high > 0.02f)
		{
			next = 0.06f;
			input.Rumble(low, high, 0.14f);
		}
	}

} // namespace TakedownRush
