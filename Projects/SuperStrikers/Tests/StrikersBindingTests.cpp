#include "StrikersBindings.h"
#include "Tests/Framework/Test.h"

#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

// Super Strikers' keys and buttons: the usual ones, changing them, and what is saved.
namespace
{

	using namespace SuperStrikers;
	using Swim::Platform::GamepadButton;
	using Swim::Platform::KeyCode;
	using Swim::Platform::MouseButton;

	std::vector<Act> All()
	{
		std::vector<Act> acts;

		for (std::size_t i = 0; i < ActCount; ++i)
		{
			acts.push_back(static_cast<Act>(i));
		}

		return acts;
	}

	bool Same(const Bindings& a, const Bindings& b)
	{
		for (const Act act : All())
		{
			for (int slot = 0; slot < Bindings::Slots; ++slot)
			{
				if (a.Get(act, slot) != b.Get(act, slot))
				{
					return false;
				}
			}
		}

		return true;
	}

} // namespace

SWIM_TEST("Strikers.Bindings", "TheUsualOnesDoNotClash")
{
	const Bindings bindings;
	SWIM_CHECK(!bindings.HasClash());
	SWIM_CHECK(bindings.Save().empty());

	for (const Act act : All())
	{
		SWIM_CHECK(bindings.IsUsual(act));

		for (int slot = 0; slot < Bindings::Slots; ++slot)
		{
			// Each on its own device, and by a name that can be written and read.
			const Press press = bindings.Get(act, slot);
			SWIM_CHECK(!press || press.OnPad() == (slot >= Bindings::KeySlots));
			SWIM_CHECK(PressFromToken(PressToken(press)) == press);
			SWIM_CHECK(!press || PressLabel(press) != "-");
			SWIM_CHECK(Bindings::Locked(act, slot) || Bindings::Refusal(act, slot, press) == nullptr);
		}
	}
}

SWIM_TEST("Strikers.Bindings", "EverythingIsInReachOfEveryDevice")
{
	const Bindings bindings;

	for (const Act act : All())
	{
		const Press a = bindings.Get(act, 0);
		const Press b = bindings.Get(act, 1);
		// The keys alone; the keys with the mouse; a gamepad, by a button or by its stick.
		SWIM_CHECK(a.Of == Press::Kind::Key || b.Of == Press::Kind::Key);
		SWIM_CHECK(static_cast<bool>(a));
		SWIM_CHECK(InfoOf(act).Stick || bindings.Get(act, 2) || bindings.Get(act, 3));
	}
}

SWIM_TEST("Strikers.Bindings", "TheUsualOnesAreThoseAskedFor")
{
	const Bindings bindings;
	SWIM_CHECK(bindings.Get(Act::Shoot, 0) == Press(MouseButton::Left));
	SWIM_CHECK(bindings.Get(Act::Tackle, 0) == Press(MouseButton::Left));
	SWIM_CHECK(bindings.Get(Act::Pass, 0) == Press(MouseButton::Right));
	SWIM_CHECK(bindings.Get(Act::Slide, 0) == Press(MouseButton::Right));
	SWIM_CHECK(bindings.Get(Act::Cross, 0) == Press(KeyCode::E));
	SWIM_CHECK(bindings.Get(Act::Through, 0) == Press(KeyCode::R));
	SWIM_CHECK(bindings.Get(Act::Shoot, 2) == Press(GamepadButton::East));
	SWIM_CHECK(bindings.Get(Act::Through, 2) == Press(GamepadButton::North));
	SWIM_CHECK(bindings.Get(Act::Pass, 2) == Press(GamepadButton::South));
	SWIM_CHECK(bindings.Get(Act::Cross, 2) == Press(GamepadButton::West));
	SWIM_CHECK(bindings.Get(Act::Chip, 2) == Press(GamepadButton::LeftShoulder));
	SWIM_CHECK(bindings.Get(Act::Driven, 2) == Press(GamepadButton::RightShoulder));
	SWIM_CHECK(bindings.Get(Act::Tackle, 2) == Press(GamepadButton::East));
	SWIM_CHECK(bindings.Get(Act::Slide, 2) == Press(GamepadButton::West));
}

SWIM_TEST("Strikers.Bindings", "AKeyInUseChangesPlaces")
{
	Bindings bindings;
	const int before = bindings.Revision();

	// Pass gets the space bar, and the shot what the pass had there.
	const auto moved = bindings.Assign(Act::Pass, 1, KeyCode::Space);
	SWIM_CHECK(bindings.Revision() != before);
	SWIM_REQUIRE_EQUAL(moved.size(), std::size_t{ 1 });
	SWIM_CHECK(moved[0].Which == Act::Shoot);
	SWIM_CHECK(bindings.Get(Act::Pass, 1) == Press(KeyCode::Space));
	SWIM_CHECK(bindings.Get(Act::Shoot, 1) == Press(KeyCode::F));
	// Without the ball it is another matter.
	SWIM_CHECK(bindings.Get(Act::Tackle, 1) == Press(KeyCode::Space));
	SWIM_CHECK(!bindings.HasClash());

	// Sprint counts at any time: both that had the key get the old one, being never wanted at once.
	bindings.Reset();
	SWIM_CHECK_EQUAL(bindings.Assign(Act::Sprint, 0, MouseButton::Left).size(), std::size_t{ 2 });
	SWIM_CHECK(bindings.Get(Act::Sprint, 0) == Press(MouseButton::Left));
	SWIM_CHECK(bindings.Get(Act::Shoot, 0) == Press(KeyCode::LeftShift) && bindings.Get(Act::Tackle, 0) == Press(KeyCode::LeftShift));
	SWIM_CHECK(!bindings.HasClash());

	// The two places of one thing to do.
	bindings.Reset();
	bindings.Assign(Act::Shoot, 0, KeyCode::Space);
	SWIM_CHECK(bindings.Get(Act::Shoot, 0) == Press(KeyCode::Space));
	SWIM_CHECK(bindings.Get(Act::Shoot, 1) == Press(MouseButton::Left));

	// One of them as usual again, whoever has its keys by now.
	bindings.Reset();
	bindings.Assign(Act::Pass, 0, MouseButton::Left);
	bindings.Reset(Act::Shoot);
	SWIM_CHECK(bindings.IsUsual(Act::Shoot));
	SWIM_CHECK(!bindings.HasClash());
	bindings.Reset();
	SWIM_CHECK(Same(bindings, Bindings{}));
}

SWIM_TEST("Strikers.Bindings", "AnyOrderOfChangesLeavesNoClash")
{
	const Press keys[] = { KeyCode::Q, KeyCode::W, KeyCode::E, KeyCode::Space, KeyCode::Num5, KeyCode::LeftAlt, MouseButton::Left, MouseButton::Right, WheelUp, WheelDown };
	const Press buttons[] = { GamepadButton::South, GamepadButton::East, GamepadButton::LeftShoulder, GamepadButton::DpadDown, LeftTrigger, RightTrigger };
	Bindings bindings;
	std::uint32_t random = 1;

	for (int i = 0; i < 4000; ++i)
	{
		random = random * 1664525u + 1013904223u;
		const Act act = static_cast<Act>((random >> 8) % ActCount);
		const int slot = static_cast<int>((random >> 16) % Bindings::Slots);
		const std::uint32_t which = random >> 20;
		bindings.Assign(act, slot, slot < Bindings::KeySlots ? keys[which % std::size(keys)] : buttons[which % std::size(buttons)]);
		SWIM_REQUIRE(!bindings.HasClash());
		SWIM_REQUIRE(bindings.Get(Act::Pause, 0) == Press(KeyCode::Escape));
		SWIM_REQUIRE(bindings.Get(Act::Pause, 2) == Press(GamepadButton::Start));
	}

	Bindings again;
	again.Load(bindings.Save());
	SWIM_CHECK(Same(again, bindings));
}

SWIM_TEST("Strikers.Bindings", "SomeKeysAreNotToBeHad")
{
	Bindings bindings;
	const Bindings usual;

	for (const Press press : { Press(KeyCode::Escape), Press(KeyCode::Delete), Press(KeyCode::Backspace), Press(KeyCode::F5), Press(KeyCode::Grave), Press(GamepadButton::South) })
	{
		SWIM_CHECK(Bindings::Refusal(Act::Shoot, 0, press) != nullptr);
		bindings.Assign(Act::Shoot, 0, press);
	}

	SWIM_CHECK(Bindings::Refusal(Act::Shoot, 2, GamepadButton::Start) != nullptr);
	SWIM_CHECK(Bindings::Refusal(Act::Shoot, 2, KeyCode::K) != nullptr);
	bindings.Clear(Act::Pause, 0);
	bindings.Clear(Act::Pause, 2);
	SWIM_CHECK(Same(bindings, usual));
}

SWIM_TEST("Strikers.Bindings", "SavedAndReadAgain")
{
	Bindings bindings;
	bindings.Assign(Act::Shoot, 1, KeyCode::K);
	bindings.Assign(Act::Swap, 1, WheelUp);
	bindings.Assign(Act::Chip, 3, LeftTrigger);
	bindings.Clear(Act::Song, 1);
	const std::string text = bindings.Save();
	Bindings again;
	again.Load(text);
	SWIM_CHECK(Same(again, bindings));
	SWIM_CHECK_EQUAL(again.Save(), text);
	SWIM_CHECK(!again.Get(Act::Song, 1));

	// Nothing saved, as before there was any of this: all as usual.
	again.Load("");
	SWIM_CHECK(Same(again, Bindings{}));

	// A usual key gives way to a chosen one; of two chosen ones one stays.
	again.Load("pass=lmb,q,-,-");
	SWIM_CHECK(!again.HasClash());
	again.Load("pass=mouse1,q,pad-b,-");
	SWIM_CHECK(again.Get(Act::Pass, 0) == Press(MouseButton::Left));
	SWIM_CHECK(!again.Get(Act::Shoot, 0));
	SWIM_CHECK(again.Get(Act::Shoot, 1) == Press(KeyCode::Space));
	SWIM_CHECK(!again.HasClash());
	again.Load("pass=x,x,x,x shoot=x");
	SWIM_CHECK(!again.HasClash());

	for (const char* garbage : { " ", "=", "=,,,", "shoot", "shoot=", "shoot=,,,,,,,,", "nobody=q,w,e,r", "pause=q,q,q,q", "\xff\xfe=\x01", "shoot=escape,f5,start,grave", "   shoot=q  pass=q  " })
	{
		again.Load(garbage);
		SWIM_CHECK(!again.HasClash());
		SWIM_CHECK(again.Get(Act::Pause, 0) == Press(KeyCode::Escape));
	}
}
