#include "Engine/Input/PressRepeat.h"
#include "Engine/Math/Dice.h"
#include "Engine/Math/Easing.h"
#include "Tests/Framework/Test.h"

#include <cmath>

SWIM_TEST("Input.PressRepeat", "Directions repeat while they are held, other buttons do not")
{
	Swim::Input::PressRepeat<2, 1> presses; // 0 repeats.
	constexpr float Step = 1.0f / 60.0f;
	int first = 0;
	int second = 0;

	for (int i = 0; i < 60; ++i)
	{
		const bool any = presses.Update({ true, true }, Step);
		SWIM_CHECK(any == (i == 0));
		first += presses.WasPressed(0) ? 1 : 0;
		second += presses.WasPressed(1) ? 1 : 0;

		if (i > 0 && static_cast<float>(i) * Step < 0.37f)
		{
			SWIM_CHECK(!presses.WasPressed(0));
		}
	}

	SWIM_CHECK(first >= 7 && first <= 9); // One, and after 0.38 s one each 0.085 s.
	SWIM_CHECK(second == 1);
}

SWIM_TEST("Input.PressRepeat", "What is held from before does not count")
{
	Swim::Input::PressRepeat<1, 1> presses;
	SWIM_CHECK(!presses.Update({ true }, 0.1f, false));
	SWIM_CHECK(presses.IsDown(0) && !presses.WasPressed(0));
	SWIM_CHECK(!presses.Update({ true }, 0.1f));
	SWIM_CHECK(!presses.WasPressed(0));
	presses.Update({ false }, 0.1f);
	SWIM_CHECK(presses.Update({ true }, 0.1f));
	presses.ClearPresses();
	SWIM_CHECK(!presses.WasPressed(0) && presses.IsDown(0));
	presses.Clear();
	SWIM_CHECK(presses.Update({ true }, 0.1f));
}

SWIM_TEST("Input.PressRepeat", "The dead zone starts again from zero")
{
	SWIM_CHECK(Swim::Input::ApplyDeadzone(0.2f, 0.2f) == 0.0f);
	SWIM_CHECK(Swim::Input::ApplyDeadzone(-1.0f, 0.2f) == -1.0f);
	SWIM_CHECK(std::abs(Swim::Input::ApplyDeadzone(0.6f, 0.2f) - 0.5f) < 1e-6f);
}

SWIM_TEST("Math.Motion", "Curves and following keep to their ends")
{
	SWIM_CHECK(Engine::Smooth01(-1.0f) == 0.0f && Engine::Smooth01(2.0f) == 1.0f && Engine::Smooth01(0.5f) == 0.5f);
	SWIM_CHECK(Engine::SmoothStep(2.0f, 4.0f, 3.0f) == 0.5f);
	SWIM_CHECK(Engine::EaseOut(0.5f) == 0.75f);
	SWIM_CHECK(Engine::MoveToward(1.0f, 2.0f, 5.0f) == 2.0f && Engine::MoveToward(1.0f, -2.0f, 0.5f) == 0.5f);
	SWIM_CHECK(Engine::WrapLength(-1.0f, 10.0f) == 9.0f && Engine::WrapLength(21.0f, 10.0f) == 1.0f && Engine::WrapLength(3.0f, 0.0f) == 3.0f);
	// Two half steps go as far as a whole one.
	const float half = Engine::FollowShare(5.0f, 0.05f);
	SWIM_CHECK(std::abs(1.0f - (1.0f - half) * (1.0f - half) - Engine::FollowShare(5.0f, 0.1f)) < 1e-6f);
}

SWIM_TEST("Math.Dice", "The same seed gives the same numbers, in their range")
{
	Engine::Dice a(77u);
	Engine::Dice b(77u);
	Engine::Dice zero(0u);
	SWIM_CHECK(zero.State != 0u);

	for (int i = 0; i < 1000; ++i)
	{
		const float value = a.Next();
		SWIM_CHECK(value == b.Next() && value >= 0.0f && value < 1.0f);
		const int pick = zero.Pick(6);
		SWIM_CHECK(pick >= 0 && pick < 6);
	}

	// Games' races and baked places hang on these: they never change.
	SWIM_CHECK(Engine::Dice(1u).Next() == static_cast<float>(270369u) / 16777216.0f);
}
