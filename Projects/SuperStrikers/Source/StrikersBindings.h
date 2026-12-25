#pragma once

#include "Engine/Platform/InputTypes.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Which key or button does what, and the ones a person has chosen instead. No device is read here:
// that is StrikersInput. Kept in the saved variable strikers_controls (StrikersSession).
namespace SuperStrikers
{

	// What can be asked for in a match, in the order of the controls page.
	enum class Act : std::uint8_t
	{
		// Any time.
		Up,
		Down,
		Left,
		Right,
		Sprint,
		Close,
		Power,
		Swap,
		Ability,
		SkillUp,
		SkillDown,
		SkillLeft,
		SkillRight,
		Pause,
		Song,

		// With the ball.
		Shoot,
		Pass,
		Cross,
		Through,
		Chip,	// Held with one of the four above, like Driven. Both: a shot with all there is.
		Driven,
		Trick,	// A skill move the way the player is being sent.

		// Without it.
		Tackle,
		Slide,
		Hit,
		Switch,
		Rush,
		Count
	};

	inline constexpr std::size_t ActCount = static_cast<std::size_t>(Act::Count);

	// One key may do one thing with the ball and another without it, but never two at once.
	enum class When : std::uint8_t
	{
		Always,
		WithBall,
		Without,
	};

	struct Press
	{
		enum class Kind : std::uint8_t
		{
			None,
			Key,	 // Code: Platform::KeyCode.
			Mouse,	 // Platform::MouseButton.
			Wheel,	 // 0 up, 1 down.
			Button,	 // Platform::GamepadButton.
			Trigger, // 0 left, 1 right.
		};

		Kind Of = Kind::None;
		std::uint8_t Code = 0;

		constexpr Press() = default;
		constexpr Press(Kind of, int code) : Of(of), Code(static_cast<std::uint8_t>(code)) {}
		constexpr Press(Swim::Platform::KeyCode key) : Press(Kind::Key, static_cast<int>(key)) {}
		constexpr Press(Swim::Platform::MouseButton button) : Press(Kind::Mouse, static_cast<int>(button)) {}
		constexpr Press(Swim::Platform::GamepadButton button) : Press(Kind::Button, static_cast<int>(button)) {}

		constexpr explicit operator bool() const { return Of != Kind::None; }

		constexpr bool OnPad() const { return Of == Kind::Button || Of == Kind::Trigger; }

		constexpr bool operator==(const Press&) const = default;
	};

	inline constexpr Press WheelUp{ Press::Kind::Wheel, 0 };
	inline constexpr Press WheelDown{ Press::Kind::Wheel, 1 };
	inline constexpr Press LeftTrigger{ Press::Kind::Trigger, 0 };
	inline constexpr Press RightTrigger{ Press::Kind::Trigger, 1 };

	// "SPACE", "LMB", "RB": what is written on it. "-" for none.
	std::string PressLabel(const Press& press);

	// As it is saved: "space", "mouse1", "pad-rb". "-" for none.
	std::string PressToken(const Press& press);
	std::optional<Press> PressFromToken(std::string_view token);

	struct ActInfo
	{
		const char* Key;	// Its name in the saved text.
		const char* Label;
		const char* Detail;
		When Context;
		const char* Stick; // What a gamepad has for it whatever is chosen; else null.
		bool Hold;		   // Goes by being held, not by the press.
	};

	const ActInfo& InfoOf(Act act);

	const char* GroupName(When context);

	class Bindings
	{

	  public:

		// Two for keyboard and mouse, then two for a gamepad.
		static constexpr int KeySlots = 2;
		static constexpr int Slots = 4;

		Bindings() { Reset(); }

		const Press& Get(Act act, int slot) const { return table[static_cast<std::size_t>(act)][static_cast<std::size_t>(slot)]; }

		// Somebody who loses a key to an Assign gets the old one, or nothing where that is taken too.
		struct Moved
		{
			Act Which = Act::Count;
			int Slot = 0;
			Press Now;
		};

		// Why this cannot be put there; null if it can.
		static const char* Refusal(Act act, int slot, const Press& press);

		// Escape and Start always pause.
		static bool Locked(Act act, int slot) { return act == Act::Pause && (slot == 0 || slot == KeySlots); }

		std::vector<Moved> Assign(Act act, int slot, const Press& press);

		void Clear(Act act, int slot);

		void Reset();

		// One of them as usual again; others move out of the way as for Assign.
		std::vector<Moved> Reset(Act act);

		bool IsUsual(Act act) const;

		// Two things at once on one key: the table never holds any, whatever was loaded.
		bool HasClash() const;

		// Only what is not as usual, so that a better layout reaches whoever never changed theirs.
		std::string Save() const;
		void Load(std::string_view text);

		// Another number after every change: prompts compare it.
		int Revision() const { return revision; }

	  private:

		static bool Overlap(Act a, Act b);
		bool Taken(Act act, int slot, const Press& press) const;
		void Put(Act act, int slot, const Press& press);

		std::array<std::array<Press, Slots>, ActCount> table{};
		int revision = 0;

	};

	Bindings& CurrentBindings();

	// "LMB  or  SPACE", for a list.
	std::string BindingText(Act act, bool gamepad);

} // namespace SuperStrikers
