#include "Engine/Input/InputSystem.h"
#include "Racing/RaceRumble.h"
#include "Tests/Framework/Test.h"

#include <algorithm>

// What the controller feels of a race.
namespace
{

	using namespace TakedownRush;

	float Felt(const RaceEvent& event, const RaceCar& me)
	{
		Swim::Input::InputSystem input;
		RaceRumble rumble;
		rumble.OnEvent(input, event, 0, me);
		return input.AdvanceRumble(0.001f).Low;
	}

	SWIM_TEST("TakedownRush", "TheControllerShakesByHowHardItWas")
	{
		RaceCar me;
		RaceEvent knock;
		knock.Kind = RaceEventKind::Impact;
		knock.Car = 0;
		knock.Value = 0.2f;
		RaceEvent bang = knock;
		bang.Value = 1.0f;
		RaceEvent theirs = bang;
		theirs.Car = 3;
		RaceEvent wreck;
		wreck.Kind = RaceEventKind::Wrecked;
		wreck.Car = 0;
		me.PreStepVelocity = { 0.0f, 0.0f, -60.0f };
		SWIM_CHECK(Felt(knock, me) > 0.0f);
		SWIM_CHECK(Felt(bang, me) > Felt(knock, me));
		SWIM_CHECK(Felt(wreck, me) > Felt(bang, me));
		SWIM_CHECK_EQUAL(Felt(theirs, me), 0.0f);
	}

	SWIM_TEST("TakedownRush", "WhatGoesOnShakesLightlyAndEnds")
	{
		Swim::Input::InputSystem input;
		RaceRumble rumble;
		RaceCar me;
		me.Grounded = true;
		me.Scrape = 1.0f;
		float most = 0.0f;
		float least = 1.0f;

		for (int i = 0; i < 120; ++i)
		{
			rumble.Update(input, me, 1.0f / 60.0f);
			const auto level = input.AdvanceRumble(1.0f / 60.0f);
			most = std::max({ most, level.Low, level.High });
			least = std::min(least, i > 1 ? level.High : 1.0f);
		}

		SWIM_CHECK(most < 0.35f);
		SWIM_CHECK(least > 0.0f);
		me.Scrape = 0.0f;

		for (int i = 0; i < 20; ++i)
		{
			rumble.Update(input, me, 1.0f / 60.0f);
			(void)input.AdvanceRumble(1.0f / 60.0f);
		}

		SWIM_CHECK_EQUAL(input.AdvanceRumble(0.001f).High, 0.0f);
	}

} // namespace
