#include "StrikersBindings.h"

#include <cctype>

namespace SuperStrikers
{

	namespace
	{

		using Swim::Platform::GamepadButton;
		using Swim::Platform::KeyCode;
		using Swim::Platform::MouseButton;
		using Row = std::array<Press, Bindings::Slots>;

		struct Name
		{
			Press What;
			const char* Token;
			const char* Label;
		};

		constexpr Name Names[] = {
			{ KeyCode::Escape, "escape", "ESC" },
			{ KeyCode::Tab, "tab", "TAB" },
			{ KeyCode::Enter, "enter", "ENTER" },
			{ KeyCode::Backspace, "backspace", "BKSP" },
			{ KeyCode::Space, "space", "SPACE" },
			{ KeyCode::LeftShift, "lshift", "SHIFT" },
			{ KeyCode::RightShift, "rshift", "R SHIFT" },
			{ KeyCode::LeftControl, "lctrl", "CTRL" },
			{ KeyCode::RightControl, "rctrl", "R CTRL" },
			{ KeyCode::LeftAlt, "lalt", "ALT" },
			{ KeyCode::RightAlt, "ralt", "R ALT" },
			{ KeyCode::Up, "up", "UP" },
			{ KeyCode::Down, "down", "DOWN" },
			{ KeyCode::Left, "left", "LEFT" },
			{ KeyCode::Right, "right", "RIGHT" },
			{ KeyCode::PageUp, "pageup", "PG UP" },
			{ KeyCode::PageDown, "pagedown", "PG DN" },
			{ KeyCode::Home, "home", "HOME" },
			{ KeyCode::End, "end", "END" },
			{ KeyCode::Insert, "insert", "INS" },
			{ KeyCode::Delete, "delete", "DEL" },
			{ MouseButton::Left, "mouse1", "LMB" },
			{ MouseButton::Right, "mouse2", "RMB" },
			{ MouseButton::Middle, "mouse3", "MMB" },
			{ MouseButton::X1, "mouse4", "MOUSE 4" },
			{ MouseButton::X2, "mouse5", "MOUSE 5" },
			{ WheelUp, "wheelup", "WHEEL UP" },
			{ WheelDown, "wheeldown", "WHEEL DOWN" },
			{ GamepadButton::South, "pad-a", "A" },
			{ GamepadButton::East, "pad-b", "B" },
			{ GamepadButton::West, "pad-x", "X" },
			{ GamepadButton::North, "pad-y", "Y" },
			{ GamepadButton::Back, "pad-back", "BACK" },
			{ GamepadButton::Start, "pad-start", "START" },
			{ GamepadButton::LeftStick, "pad-ls", "L3" },
			{ GamepadButton::RightStick, "pad-rs", "R3" },
			{ GamepadButton::LeftShoulder, "pad-lb", "LB" },
			{ GamepadButton::RightShoulder, "pad-rb", "RB" },
			{ GamepadButton::DpadUp, "pad-up", "D-PAD UP" },
			{ GamepadButton::DpadDown, "pad-down", "D-PAD DOWN" },
			{ GamepadButton::DpadLeft, "pad-left", "D-PAD LEFT" },
			{ GamepadButton::DpadRight, "pad-right", "D-PAD RIGHT" },
			{ LeftTrigger, "pad-lt", "LT" },
			{ RightTrigger, "pad-rt", "RT" },
		};

		constexpr Press Nothing{};

		struct Entry
		{
			ActInfo Info;
			Row Usual;
		};

		// Left hand on W A S D. The first key goes with a hand on the mouse, the second with that hand on
		// the keys beside them (F G H, R T, V B N), where the space bar is the shot. What is held while
		// something else is pressed is a modifier key or on another row than the moving keys, for keyboards
		// that lose the third key of some threes. E and Q are such a third key beside W with D or A: so
		// each has a second one that is not.
		constexpr std::array<Entry, ActCount> Entries = { {
			{ { "up", "Run up", "Away from the camera. In a match these four also aim.", When::Always, "LEFT STICK", true }, { KeyCode::W, Nothing, Nothing, Nothing } },
			{ { "down", "Run down", "Towards the camera.", When::Always, "LEFT STICK", true }, { KeyCode::S, Nothing, Nothing, Nothing } },
			{ { "left", "Run left", "", When::Always, "LEFT STICK", true }, { KeyCode::A, Nothing, Nothing, Nothing } },
			{ { "right", "Run right", "", When::Always, "LEFT STICK", true }, { KeyCode::D, Nothing, Nothing, Nothing } },
			{ { "sprint", "Sprint", "Held.", When::Always, nullptr, true }, { KeyCode::LeftShift, KeyCode::RightShift, RightTrigger, Nothing } },
			{ { "close", "Close control, jockey", "Held. The ball stays at the feet, and shots are placed with a curl. Without the ball: stay in front of them.", When::Always, nullptr, true },
				{ KeyCode::C, MouseButton::X1, LeftTrigger, Nothing } },
			{ { "power", "Use the power-up", "The one in front.", When::Always, nullptr, false }, { KeyCode::X, MouseButton::X2, GamepadButton::LeftStick, GamepadButton::DpadRight } },
			{ { "swap", "Swap power-ups", "Brings the other one to the front.", When::Always, nullptr, false }, { KeyCode::Z, WheelDown, GamepadButton::DpadLeft, Nothing } },
			{ { "ability", "The captain's own move", "When its gauge is full.", When::Always, nullptr, false }, { KeyCode::Num1, MouseButton::Middle, GamepadButton::RightStick, Nothing } },
			{ { "skillup", "Skill up", "A skill move that way. Without the ball: switch to the player over there.", When::Always, "RIGHT STICK", false }, { KeyCode::Up, Nothing, Nothing, Nothing } },
			{ { "skilldown", "Skill down", "A skill move that way. Without the ball: switch to the player over there.", When::Always, "RIGHT STICK", false }, { KeyCode::Down, Nothing, Nothing, Nothing } },
			{ { "skillleft", "Skill left", "A skill move that way. Without the ball: switch to the player over there.", When::Always, "RIGHT STICK", false }, { KeyCode::Left, Nothing, Nothing, Nothing } },
			{ { "skillright", "Skill right", "A skill move that way. Without the ball: switch to the player over there.", When::Always, "RIGHT STICK", false }, { KeyCode::Right, Nothing, Nothing, Nothing } },
			{ { "pause", "Pause", "Escape and Start always do.", When::Always, nullptr, false }, { KeyCode::Escape, KeyCode::P, GamepadButton::Start, Nothing } },
			{ { "song", "Next song", "", When::Always, nullptr, false }, { KeyCode::Tab, KeyCode::M, GamepadButton::Back, Nothing } },

			{ { "shoot", "Shoot, clear", "Tap to place it, hold for power. Near your own goal a tap clears the ball.", When::WithBall, nullptr, false },
				{ MouseButton::Left, KeyCode::Space, GamepadButton::East, Nothing } },
			{ { "pass", "Pass", "To whoever stands where you point.", When::WithBall, nullptr, false }, { MouseButton::Right, KeyCode::F, GamepadButton::South, Nothing } },
			{ { "cross", "Cross, long ball", "High, to somebody further away.", When::WithBall, nullptr, false }, { KeyCode::E, KeyCode::G, GamepadButton::West, Nothing } },
			{ { "through", "Through ball", "Ahead of a runner.", When::WithBall, nullptr, false }, { KeyCode::R, KeyCode::T, GamepadButton::North, Nothing } },
			{ { "chip", "Hold for a chip", "Held with a shot or a pass: lifted over them. With DRIVEN as well, a tap winds a shot up all the way. Held as a ball comes, or with a skill move: up in the air it goes, for a volley.", When::WithBall, nullptr, true },
				{ KeyCode::LeftControl, KeyCode::B, GamepadButton::LeftShoulder, Nothing } },
			{ { "driven", "Hold for a driven ball", "Held with a shot, a pass or a cross: low and hard. With CHIP as well, a tap winds a shot up all the way. Held as a pass comes: let it run. Without the ball: a second player presses.", When::WithBall, nullptr, true },
				{ KeyCode::V, KeyCode::N, GamepadButton::RightShoulder, Nothing } },
			{ { "trick", "Skill move", "The way you are running or pointing; standing still, back.", When::WithBall, "RIGHT STICK", false }, { KeyCode::Q, KeyCode::H, Nothing, Nothing } },

			{ { "tackle", "Standing tackle", "", When::Without, nullptr, false }, { MouseButton::Left, KeyCode::Space, GamepadButton::East, Nothing } },
			{ { "slide", "Slide tackle", "Miss, and you are on the ground.", When::Without, nullptr, false }, { MouseButton::Right, KeyCode::F, GamepadButton::West, Nothing } },
			{ { "hit", "Big hit", "Shoulder them over, with the ball or without.", When::Without, nullptr, false }, { KeyCode::R, KeyCode::T, GamepadButton::North, Nothing } },
			{ { "switch", "Switch player", "To whoever gets to the ball first.", When::Without, nullptr, false }, { KeyCode::Q, KeyCode::H, GamepadButton::South, GamepadButton::LeftShoulder } },
			{ { "rush", "Send the keeper out", "", When::Without, nullptr, false }, { KeyCode::Num2, KeyCode::B, GamepadButton::DpadUp, Nothing } },
		} };

		const Entry& EntryOf(Act act) { return Entries[static_cast<std::size_t>(act)]; }

		// The slots of the same device.
		int FirstOf(int slot) { return slot < Bindings::KeySlots ? 0 : Bindings::KeySlots; }

		int LastOf(int slot) { return slot < Bindings::KeySlots ? Bindings::KeySlots : Bindings::Slots; }

	} // namespace

	std::string PressLabel(const Press& press)
	{
		if (press.Of == Press::Kind::Key)
		{
			const auto key = static_cast<KeyCode>(press.Code);

			if (key >= KeyCode::A && key <= KeyCode::Z)
			{
				return std::string(1, static_cast<char>('A' + press.Code - static_cast<int>(KeyCode::A)));
			}

			if (key >= KeyCode::Num0 && key <= KeyCode::Num9)
			{
				return std::string(1, static_cast<char>('0' + press.Code - static_cast<int>(KeyCode::Num0)));
			}
		}

		for (const Name& name : Names)
		{
			if (name.What == press)
			{
				return name.Label;
			}
		}

		return "-";
	}

	std::string PressToken(const Press& press)
	{
		if (press.Of == Press::Kind::Key && press.Code >= static_cast<int>(KeyCode::A) && press.Code <= static_cast<int>(KeyCode::Num9))
		{
			std::string text = PressLabel(press);
			text[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(text[0])));
			return text;
		}

		for (const Name& name : Names)
		{
			if (name.What == press)
			{
				return name.Token;
			}
		}

		return "-";
	}

	std::optional<Press> PressFromToken(std::string_view token)
	{
		if (token == "-")
		{
			return Press{};
		}

		if (token.size() == 1 && token[0] >= 'a' && token[0] <= 'z')
		{
			return Press(Press::Kind::Key, static_cast<int>(KeyCode::A) + token[0] - 'a');
		}

		if (token.size() == 1 && token[0] >= '0' && token[0] <= '9')
		{
			return Press(Press::Kind::Key, static_cast<int>(KeyCode::Num0) + token[0] - '0');
		}

		for (const Name& name : Names)
		{
			if (token == name.Token)
			{
				return name.What;
			}
		}

		return std::nullopt;
	}

	const ActInfo& InfoOf(Act act) { return EntryOf(act).Info; }

	const char* GroupName(When context) { return context == When::Always ? "ANY TIME" : context == When::WithBall ? "WITH THE BALL" : "WITHOUT IT"; }

	bool Bindings::Overlap(Act a, Act b)
	{
		const When x = InfoOf(a).Context;
		const When y = InfoOf(b).Context;
		return x == y || x == When::Always || y == When::Always;
	}

	const char* Bindings::Refusal(Act act, int slot, const Press& press)
	{
		if (Locked(act, slot))
		{
			return "This one always pauses.";
		}

		if (!press)
		{
			return nullptr;
		}

		if (press.OnPad() != (slot >= KeySlots))
		{
			return slot >= KeySlots ? "That is not on a gamepad." : "That is not on the keyboard or the mouse.";
		}

		if (press.Of == Press::Kind::Key)
		{
			switch (static_cast<KeyCode>(press.Code))
			{
			case KeyCode::Escape:
				return "Escape always pauses.";
			case KeyCode::Backspace:
			case KeyCode::Delete:
				return "This key empties a place here.";
			default:
				break;
			}
		}

		if (press == Press(GamepadButton::Start))
		{
			return "Start always pauses.";
		}

		// The console, the function keys and the system's own have no name here.
		return PressToken(press) == "-" ? "That one cannot be used." : nullptr;
	}

	bool Bindings::Taken(Act act, int slot, const Press& press) const
	{
		for (std::size_t i = 0; i < ActCount; ++i)
		{
			const Act other = static_cast<Act>(i);

			for (int s = FirstOf(slot); press && s < LastOf(slot); ++s)
			{
				if ((other != act || s != slot) && Overlap(act, other) && Get(other, s) == press)
				{
					return true;
				}
			}
		}

		return false;
	}

	void Bindings::Put(Act act, int slot, const Press& press)
	{
		table[static_cast<std::size_t>(act)][static_cast<std::size_t>(slot)] = press;
		++revision;
	}

	std::vector<Bindings::Moved> Bindings::Assign(Act act, int slot, const Press& press)
	{
		std::vector<Moved> moved;

		if (Refusal(act, slot, press) || Get(act, slot) == press)
		{
			return moved;
		}

		const Press old = Get(act, slot);
		Put(act, slot, press);

		for (std::size_t i = 0; press && i < ActCount; ++i)
		{
			const Act other = static_cast<Act>(i);

			for (int s = FirstOf(slot); s < LastOf(slot); ++s)
			{
				if ((other != act || s != slot) && Overlap(act, other) && Get(other, s) == press)
				{
					Put(other, s, Taken(other, s, old) ? Press{} : old);
					moved.push_back({ other, s, Get(other, s) });
				}
			}
		}

		return moved;
	}

	void Bindings::Clear(Act act, int slot)
	{
		if (!Locked(act, slot) && Get(act, slot))
		{
			Put(act, slot, {});
		}
	}

	void Bindings::Reset()
	{
		for (std::size_t i = 0; i < ActCount; ++i)
		{
			table[i] = Entries[i].Usual;
		}

		++revision;
	}

	std::vector<Bindings::Moved> Bindings::Reset(Act act)
	{
		std::vector<Moved> all;

		for (int slot = 0; slot < Slots; ++slot)
		{
			for (const Moved& moved : Assign(act, slot, EntryOf(act).Usual[static_cast<std::size_t>(slot)]))
			{
				if (moved.Which != act)
				{
					all.push_back(moved);
				}
			}
		}

		return all;
	}

	bool Bindings::IsUsual(Act act) const { return table[static_cast<std::size_t>(act)] == EntryOf(act).Usual; }

	bool Bindings::HasClash() const
	{
		for (std::size_t i = 0; i < ActCount; ++i)
		{
			for (int slot = 0; slot < Slots; ++slot)
			{
				if (Taken(static_cast<Act>(i), slot, Get(static_cast<Act>(i), slot)))
				{
					return true;
				}
			}
		}

		return false;
	}

	std::string Bindings::Save() const
	{
		std::string text;

		for (std::size_t i = 0; i < ActCount; ++i)
		{
			const Act act = static_cast<Act>(i);

			if (IsUsual(act))
			{
				continue;
			}

			text += text.empty() ? "" : " ";
			text += InfoOf(act).Key;

			for (int slot = 0; slot < Slots; ++slot)
			{
				text += (slot == 0 ? "=" : ",") + PressToken(Get(act, slot));
			}
		}

		return text;
	}

	void Bindings::Load(std::string_view text)
	{
		Reset();
		std::array<bool, ActCount> chosen{};

		while (!text.empty())
		{
			const std::size_t end = text.find(' ');
			const std::string_view one = text.substr(0, end);
			text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
			const std::size_t equals = one.find('=');

			if (equals == std::string_view::npos)
			{
				continue;
			}

			for (std::size_t i = 0; i < ActCount; ++i)
			{
				if (one.substr(0, equals) != Entries[i].Info.Key)
				{
					continue;
				}

				const Act act = static_cast<Act>(i);
				std::string_view rest = one.substr(equals + 1);
				chosen[i] = true;

				for (int slot = 0; slot < Slots && !rest.empty(); ++slot)
				{
					const std::size_t comma = rest.find(',');
					const auto press = PressFromToken(rest.substr(0, comma));
					rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);

					// A key this version does not know leaves the usual one.
					if (press && !Refusal(act, slot, *press))
					{
						Put(act, slot, *press);
					}
				}
			}
		}

		// The usual keys give way to the chosen ones; of two chosen ones the first stays.
		for (const bool keep : { false, true })
		{
			for (std::size_t i = ActCount; i-- > 0;)
			{
				for (int slot = Slots; slot-- > 0;)
				{
					const Act act = static_cast<Act>(i);

					if (chosen[i] == keep && !Locked(act, slot) && Taken(act, slot, Get(act, slot)))
					{
						Put(act, slot, {});
					}
				}
			}
		}
	}

	Bindings& CurrentBindings()
	{
		static Bindings bindings;
		return bindings;
	}

	std::string BindingText(Act act, bool gamepad)
	{
		std::string text = gamepad && InfoOf(act).Stick ? InfoOf(act).Stick : "";

		for (int slot = gamepad ? Bindings::KeySlots : 0; slot < (gamepad ? Bindings::Slots : Bindings::KeySlots); ++slot)
		{
			if (const Press& press = CurrentBindings().Get(act, slot))
			{
				text += (text.empty() ? "" : "  or  ") + PressLabel(press);
			}
		}

		return text.empty() ? std::string("-") : text;
	}

} // namespace SuperStrikers
