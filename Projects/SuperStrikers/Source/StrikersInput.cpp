#include "StrikersInput.h"

#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace SuperStrikers
{

	namespace
	{

		using Swim::Platform::GamepadAxis;
		using Swim::Platform::GamepadButton;
		using Swim::Platform::KeyCode;
		using Swim::Platform::MouseButton;

		constexpr float TriggerDown = 0.3f;
		constexpr float NotchSeconds = 0.08f; // Longer than a tick at any speed of the game.

		// A hand on the mouse, or both on the keys: which of the two keys of an act is shown.
		bool mouseInHand = true;

		// Round, so that a diagonal is as easy to reach as straight ahead; full a little before the rim.
		glm::vec2 Stick(float x, float y, float zone)
		{
			const glm::vec2 raw(x, y);
			const float l = Length(raw);

			if (l <= zone)
			{
				return glm::vec2(0.0f);
			}

			return raw / l * std::min(1.0f, (l - zone) / (0.94f - zone));
		}

		// The first that is down, or nothing.
		Press KeyOrMouse(const Swim::Input::InputSystem& input)
		{
			for (int b = static_cast<int>(MouseButton::Left); b < static_cast<int>(MouseButton::Count); ++b)
			{
				if (input.IsMouseButtonDown(static_cast<MouseButton>(b)))
				{
					return static_cast<MouseButton>(b);
				}
			}

			for (int k = static_cast<int>(KeyCode::Unknown) + 1; k < static_cast<int>(KeyCode::Count); ++k)
			{
				if (input.IsKeyDown(static_cast<KeyCode>(k)))
				{
					return static_cast<KeyCode>(k);
				}
			}

			if (const float wheel = input.GetMouseScrollDelta(); wheel != 0.0f)
			{
				return wheel > 0.0f ? WheelUp : WheelDown;
			}

			return {};
		}

		Press PadPress(const Swim::Input::InputSystem& input)
		{
			for (int b = static_cast<int>(GamepadButton::Unknown) + 1; b < static_cast<int>(GamepadButton::Count); ++b)
			{
				if (static_cast<GamepadButton>(b) != GamepadButton::Guide && input.IsAnyGamepadButtonDown(static_cast<GamepadButton>(b)))
				{
					return static_cast<GamepadButton>(b);
				}
			}

			if (input.GetAnyGamepadAxis(GamepadAxis::LeftTrigger) > TriggerDown)
			{
				return LeftTrigger;
			}

			return input.GetAnyGamepadAxis(GamepadAxis::RightTrigger) > TriggerDown ? RightTrigger : Press{};
		}

		// The Act behind a prompt; Count for those that have none of their own.
		Act ActOf(Button button)
		{
			switch (button)
			{
			case Button::Sprint:
				return Act::Sprint;
			case Button::Close:
				return Act::Close;
			case Button::Power:
				return Act::Power;
			case Button::Swap:
				return Act::Swap;
			case Button::Ability:
				return Act::Ability;
			case Button::Pause:
				return Act::Pause;
			case Button::Song:
				return Act::Song;
			case Button::Shoot:
				return Act::Shoot;
			case Button::Pass:
				return Act::Pass;
			case Button::Lob:
				return Act::Cross;
			case Button::Through:
				return Act::Through;
			case Button::Chip:
				return Act::Chip;
			case Button::Driven:
				return Act::Driven;
			case Button::Tackle:
				return Act::Tackle;
			case Button::Slide:
				return Act::Slide;
			case Button::Hit:
				return Act::Hit;
			case Button::Switch:
				return Act::Switch;
			case Button::Rush:
				return Act::Rush;
			default:
				return Act::Count;
			}
		}

		Press Shown(Act act, bool onPad)
		{
			const Bindings& bindings = CurrentBindings();
			const int first = onPad ? Bindings::KeySlots : 0;
			const Press a = bindings.Get(act, first);
			const Press b = bindings.Get(act, first + 1);

			if (!a || !b || onPad)
			{
				return a ? a : b;
			}

			// The one for the hands as they are, if only one of the two is.
			const bool aKey = a.Of == Press::Kind::Key;
			const bool bKey = b.Of == Press::Kind::Key;
			return aKey != bKey && !mouseInHand ? (aKey ? a : b) : a;
		}

		// "WASD", "ARROWS", or the four one after another.
		std::string FourKeys(Act up, Act left, Act down, Act right)
		{
			std::string text;
			bool letters = true;

			for (const Act act : { up, left, down, right })
			{
				const std::string one = PressLabel(Shown(act, false));
				letters = letters && one.size() == 1;
				text += (text.empty() ? "" : " ") + one;
			}

			if (letters)
			{
				std::erase(text, ' ');
			}

			return text == "UP LEFT DOWN RIGHT" ? std::string("ARROWS") : text;
		}

	} // namespace

	bool StrikersInput::AnythingDown(const Engine::Scene& scene)
	{
		const auto* input = scene.GetInputSystem();
		return input && (KeyOrMouse(*input) || PadPress(*input));
	}

	Press StrikersInput::DownNow(const Engine::Scene& scene, bool onPad)
	{
		const auto* input = scene.GetInputSystem();
		return !input ? Press{} : onPad ? PadPress(*input) : KeyOrMouse(*input);
	}

	void StrikersInput::Poll(const Engine::Scene& scene, float realDt, bool live)
	{
		play = {};
		presses.ClearPresses();
		any = clicked = false;
		const auto* input = scene.GetInputSystem();
		const auto* render = scene.GetRenderServices();

		if (!input || (render && render->Ui && render->Ui->GetInputFrame().KeyboardCaptured))
		{
			// What is held when it comes back was not pressed for us.
			primed = false;
			spent.fill(true);
			return;
		}

		const auto key = [&](KeyCode k) { return input->IsKeyDown(k); };
		const auto button = [&](GamepadButton b) { return input->IsAnyGamepadButtonDown(b); };
		const auto axis = [&](GamepadAxis a) { return input->GetAnyGamepadAxis(a); };
		const float wheel = input->GetMouseScrollDelta();
		notch[0] = wheel > 0.0f ? NotchSeconds : std::max(0.0f, notch[0] - realDt);
		notch[1] = wheel < 0.0f ? NotchSeconds : std::max(0.0f, notch[1] - realDt);
		const auto pointer = input->GetMousePositionDelta();
		moved = pointer.X != 0.0f || pointer.Y != 0.0f ? 0.1f : std::max(0.0f, moved - realDt);
		const auto isDown = [&](const Press& press)
		{
			switch (press.Of)
			{
			case Press::Kind::Key:
				return key(static_cast<KeyCode>(press.Code));
			case Press::Kind::Mouse:
				return input->IsMouseButtonDown(static_cast<MouseButton>(press.Code));
			case Press::Kind::Wheel:
				return notch[press.Code & 1] > 0.0f;
			case Press::Kind::Button:
				return button(static_cast<GamepadButton>(press.Code));
			case Press::Kind::Trigger:
				return axis(press == LeftTrigger ? GamepadAxis::LeftTrigger : GamepadAxis::RightTrigger) > TriggerDown;
			default:
				return false;
			}
		};

		// --- Which of the things to do are asked for. ---------------------------------------------
		const Bindings& bindings = CurrentBindings();
		std::array<bool, ActCount> does{};

		for (std::size_t i = 0; i < ActCount; ++i)
		{
			const Act act = static_cast<Act>(i);
			std::array<bool, Bindings::Slots> slots{};

			for (int slot = 0; slot < Bindings::Slots; ++slot)
			{
				slots[static_cast<std::size_t>(slot)] = isDown(bindings.Get(act, slot));
			}

			does[i] = std::any_of(slots.begin(), slots.end(), [](bool value) { return value; });
			spent[i] = does[i] && (spent[i] || !live) && !InfoOf(act).Hold;

			// A key that has a twin on one of the mouse's two buttons: both hands are on the keys.
			for (int slot = 0; slot < Bindings::KeySlots; ++slot)
			{
				const Press twin = bindings.Get(act, 1 - slot);

				if (slots[static_cast<std::size_t>(slot)] && bindings.Get(act, slot).Of == Press::Kind::Key && (twin == Press(MouseButton::Left) || twin == Press(MouseButton::Right)))
				{
					mouseInHand = false;
				}
			}
		}

		for (int b = static_cast<int>(MouseButton::Left); b < static_cast<int>(MouseButton::Count); ++b)
		{
			mouseInHand = mouseInHand || input->IsMouseButtonDown(static_cast<MouseButton>(b));
		}

		const auto wants = [&](Act act) { return does[static_cast<std::size_t>(act)] && !spent[static_cast<std::size_t>(act)]; };
		const auto way = [&](Act left, Act right, Act up, Act down)
		{
			const glm::vec2 to((wants(right) ? 1.0f : 0.0f) - (wants(left) ? 1.0f : 0.0f), (wants(down) ? 1.0f : 0.0f) - (wants(up) ? 1.0f : 0.0f));
			return Length(to) > 0.0f ? Unit(to) : to;
		};

		// --- Playing. The camera looks along -z: down on the stick is towards it. -----------------
		const glm::vec2 leftStick = Stick(axis(GamepadAxis::LeftX), axis(GamepadAxis::LeftY), 0.18f);
		const glm::vec2 rightStick = Stick(axis(GamepadAxis::RightX), axis(GamepadAxis::RightY), 0.3f);

		if (live)
		{
			const glm::vec2 letters = way(Act::Left, Act::Right, Act::Up, Act::Down);
			const glm::vec2 arrows = way(Act::SkillLeft, Act::SkillRight, Act::SkillUp, Act::SkillDown);
			play.Move = Length(letters) > 0.0f ? letters : leftStick;
			play.Skill = Length(arrows) > 0.0f ? arrows : rightStick;
			play.Sprint = wants(Act::Sprint);
			play.Close = wants(Act::Close);
			play.Pass = wants(Act::Pass);
			play.Shoot = wants(Act::Shoot);
			play.Lob = wants(Act::Cross);
			play.Through = wants(Act::Through);
			play.Chip = wants(Act::Chip);
			play.Driven = wants(Act::Driven);
			play.Trick = wants(Act::Trick);
			play.Tackle = wants(Act::Tackle);
			play.Slide = wants(Act::Slide);
			play.Hit = wants(Act::Hit);
			play.Switch = wants(Act::Switch);
			play.Power = wants(Act::Power);
			play.Swap = wants(Act::Swap);
			play.Ability = wants(Act::Ability);
			play.Rush = wants(Act::Rush);
		}

		// --- Buttons with edges. ----------------------------------------------------------------
		std::array<bool, static_cast<std::size_t>(Pad::Count)> now{};
		const auto set = [&](Pad pad, bool value) { now[static_cast<std::size_t>(pad)] = value; };
		set(Pad::Up, key(KeyCode::Up) || key(KeyCode::W) || button(GamepadButton::DpadUp) || leftStick.y < -0.5f);
		set(Pad::Down, key(KeyCode::Down) || key(KeyCode::S) || button(GamepadButton::DpadDown) || leftStick.y > 0.5f);
		set(Pad::Left, key(KeyCode::Left) || key(KeyCode::A) || button(GamepadButton::DpadLeft) || leftStick.x < -0.5f);
		set(Pad::Right, key(KeyCode::Right) || key(KeyCode::D) || button(GamepadButton::DpadRight) || leftStick.x > 0.5f);
		set(Pad::Confirm, key(KeyCode::Enter) || key(KeyCode::Space) || button(GamepadButton::South));
		set(Pad::Back, key(KeyCode::Escape) || key(KeyCode::Backspace) || button(GamepadButton::East));
		set(Pad::PageLeft, key(KeyCode::Q) || key(KeyCode::PageUp) || button(GamepadButton::LeftShoulder));
		set(Pad::PageRight, key(KeyCode::E) || key(KeyCode::PageDown) || button(GamepadButton::RightShoulder));
		set(Pad::Extra, key(KeyCode::R) || button(GamepadButton::West));
		set(Pad::More, key(KeyCode::T) || button(GamepadButton::North));
		// Escape is the pause screen's own.
		set(Pad::Pause, isDown(bindings.Get(Act::Pause, 1)) || isDown(bindings.Get(Act::Pause, 2)) || isDown(bindings.Get(Act::Pause, 3)));
		set(Pad::Song, does[static_cast<std::size_t>(Act::Song)]);

		// A key still down from the screen before is not a press here.
		any = presses.Update(now, realDt, primed);
		clicked = primed && input->IsMouseButtonTriggered(MouseButton::Left);
		primed = true;

		// Which of the two is in the hands.
		if (KeyOrMouse(*input))
		{
			gamepad = false;
		}
		else if (Length(leftStick) > 0.35f || Length(rightStick) > 0.35f || PadPress(*input))
		{
			gamepad = true;
		}
	}

	Press PromptPress(Button button, bool gamepad)
	{
		switch (button)
		{
		case Button::Confirm:
			return gamepad ? Press(GamepadButton::South) : Press(KeyCode::Enter);
		case Button::Back:
			return gamepad ? Press(GamepadButton::East) : Press(KeyCode::Escape);
		case Button::PageLeft:
			return gamepad ? Press(GamepadButton::LeftShoulder) : Press(KeyCode::Q);
		case Button::PageRight:
			return gamepad ? Press(GamepadButton::RightShoulder) : Press(KeyCode::E);
		case Button::Extra:
			return gamepad ? Press(GamepadButton::West) : Press(KeyCode::R);
		case Button::More:
			return gamepad ? Press(GamepadButton::North) : Press(KeyCode::T);
		case Button::Skill:
			return gamepad ? Press{} : Shown(Act::Trick, false);
		case Button::Move:
			return {};
		default:
			return Shown(ActOf(button), gamepad);
		}
	}

	std::string ButtonLabel(Button button, bool gamepad)
	{
		if (const Press press = PromptPress(button, gamepad))
		{
			return PressLabel(press);
		}

		if (button == Button::Move)
		{
			return gamepad ? std::string("LS") : FourKeys(Act::Up, Act::Left, Act::Down, Act::Right);
		}

		if (button == Button::Skill)
		{
			return gamepad ? std::string("RS") : FourKeys(Act::SkillUp, Act::SkillLeft, Act::SkillDown, Act::SkillRight);
		}

		return "-";
	}

	int PromptStamp() { return CurrentBindings().Revision() * 4 + (mouseInHand ? 2 : 0) + (StrikersInput::UsingGamepad() ? 1 : 0); }

} // namespace SuperStrikers
