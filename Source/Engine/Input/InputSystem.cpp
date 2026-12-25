#include "InputSystem.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace Swim::Input
{

	namespace
	{

		template<typename T>
		size_t ToIndex(T value)
		{
			return static_cast<size_t>(value);
		}

	}

	void InputSystem::Reset()
	{
		keyState = {};
		scanCodeState = {};
		mouseButtonState = {};
		gamepads.clear();
		rumbles.clear();
		gamepadInUse = 0;
		cursorShape = Platform::CursorShape::Arrow;
		cursorImage.reset();
		hasFocus = true;
		windowSize = {};
		mouseWheelDelta = 0.0f;
		deferredMouseWheelDelta = 0.0f;
		mousePosition = {};
		mouseDelta = {};
		deferredMouseDelta = {};
		textInput.clear();
		deferredTextInput.clear();
		fileDrops.clear();
		deferredFileDrops.clear();
		dropHovering = false;
		keyPresses.clear();
		deferredKeyPresses.clear();
		textEditEvents.clear();
		deferredTextEditEvents.clear();
		textCompositionUpdated = false;
		deferredTextCompositionUpdated = false;
		textComposition.clear();
		deferredTextComposition.clear();
		textCompositionStart = 0;
		textCompositionLength = 0;
		deferredTextCompositionStart = 0;
		deferredTextCompositionLength = 0;
	}

	void InputSystem::AdvanceFrame()
	{
		AdvanceButtonStates(keyState);
		AdvanceButtonStates(scanCodeState);
		AdvanceButtonStates(mouseButtonState);

		for (auto& [device, gamepad] : gamepads)
		{
			(void)device;
			AdvanceButtonStates(gamepad.Buttons);
			gamepad.Axes = gamepad.DeferredAxes;
		}

		if (!hasFocus)
		{
			ReleaseFocusSensitiveState();
		}

		mouseDelta = deferredMouseDelta;
		deferredMouseDelta = {};
		mouseWheelDelta = deferredMouseWheelDelta;
		deferredMouseWheelDelta = 0.0f;

		textInput = std::move(deferredTextInput);
		deferredTextInput.clear();
		fileDrops = std::move(deferredFileDrops);
		deferredFileDrops.clear();
		keyPresses = std::move(deferredKeyPresses);
		deferredKeyPresses.clear();
		textEditEvents = std::move(deferredTextEditEvents);
		deferredTextEditEvents.clear();
		textCompositionUpdated = deferredTextCompositionUpdated;
		deferredTextCompositionUpdated = false;
		textComposition = std::move(deferredTextComposition);
		deferredTextComposition.clear();
		textCompositionStart = deferredTextCompositionStart;
		textCompositionLength = deferredTextCompositionLength;
		deferredTextCompositionStart = 0;
		deferredTextCompositionLength = 0;
	}

	void InputSystem::Follow(const InputSystem& source, const Pass& pass)
	{
		hasFocus = source.hasFocus;
		gamepadInUse = pass.Gamepads ? source.gamepadInUse : 0;
		windowSize = source.windowSize;
		const auto release = [](ButtonState& state)
		{
			state.Current = state.Deferred = false;
		};
		const bool keys = pass.Keys && hasFocus;
		FollowButtonStates(keyState, source.keyState, keys);
		FollowButtonStates(scanCodeState, source.scanCodeState, keys);
		FollowButtonStates(mouseButtonState, source.mouseButtonState, pass.Buttons && hasFocus);

		for (const Platform::KeyCode key : pass.Withheld)
		{
			release(keyState[ToIndex(key)]);
		}

		for (const Platform::ScanCode key : pass.WithheldPhysical)
		{
			release(scanCodeState[ToIndex(key)]);
		}

		std::erase_if(gamepads,
			[&](const auto& entry)
			{
				return !source.gamepads.contains(entry.first);
			});

		for (const auto& [device, from] : source.gamepads)
		{
			auto& gamepad = gamepads[device];
			FollowButtonStates(gamepad.Buttons, from.Buttons, pass.Gamepads);
			gamepad.Axes = pass.Gamepads ? from.Axes : decltype(from.Axes){};
			gamepad.DeferredAxes = gamepad.Axes;
		}

		mousePosition = pass.Pointer ? source.mousePosition : mousePosition;
		mouseDelta = pass.Pointer ? source.mouseDelta : Platform::Float2{};
		mouseWheelDelta = pass.Pointer ? source.mouseWheelDelta : 0.0f;
		keyPresses.clear();
		textInput.clear();
		textEditEvents.clear();
		textCompositionUpdated = keys && source.textCompositionUpdated;
		textComposition = keys ? source.textComposition : std::string();
		textCompositionStart = keys ? source.textCompositionStart : 0;
		textCompositionLength = keys ? source.textCompositionLength : 0;

		if (!keys)
		{
			return;
		}

		const auto withheld = [&](Platform::KeyCode key)
		{
			return std::find(pass.Withheld.begin(), pass.Withheld.end(), key) != pass.Withheld.end();
		};
		textInput = source.textInput;
		std::copy_if(source.keyPresses.begin(), source.keyPresses.end(), std::back_inserter(keyPresses),
			[&](Platform::KeyCode key)
			{
				return !withheld(key);
			});
		std::copy_if(source.textEditEvents.begin(), source.textEditEvents.end(), std::back_inserter(textEditEvents),
			[&](const TextEditEvent& event)
			{
				return !withheld(event.Key);
			});
	}

	// Key and physical-key state, plus the press and text-edit queues.
	void InputSystem::ProcessKeyEvent(const Platform::InputEvent& event)
	{
		gamepadInUse = 0;
		const bool down = event.Type == Platform::InputEventType::KeyDown;
		const size_t keyIndex = ToIndex(event.Key);

		if (keyIndex > 0 && keyIndex < keyState.size())
		{
			keyState[keyIndex].Deferred = down;

			if (down)
			{
				deferredKeyPresses.push_back(event.Key);
				deferredTextEditEvents.push_back({ event.Key, {}, event.Repeat });
			}
		}

		const size_t scanCodeIndex = ToIndex(event.PhysicalKey);

		if (scanCodeIndex > 0 && scanCodeIndex < scanCodeState.size())
		{
			scanCodeState[scanCodeIndex].Deferred = down;
		}
	}

	void InputSystem::ProcessInputEvent(const Platform::InputEvent& event)
	{
		using namespace Platform;

		switch (event.Type)
		{
			case InputEventType::KeyDown:
			case InputEventType::KeyUp:
			{
				ProcessKeyEvent(event);
				break;
			}

			case InputEventType::MouseButtonDown:
			case InputEventType::MouseButtonUp:
			{
				gamepadInUse = 0;
				const size_t index = ToIndex(event.Mouse);

				if (index > 0 && index < mouseButtonState.size())
				{
					mouseButtonState[index].Deferred = event.Type == InputEventType::MouseButtonDown;
				}

				mousePosition = event.Position;
				break;
			}

			case InputEventType::MouseMove:
				mousePosition = event.Position;
				deferredMouseDelta.X += event.Delta.X;
				deferredMouseDelta.Y += event.Delta.Y;
				break;

			case InputEventType::MouseWheel:
				deferredMouseWheelDelta += event.Delta.Y;
				break;

			case InputEventType::TextInput:

				if (!event.Text.empty())
				{
					deferredTextInput.push_back(event.Text);
					deferredTextEditEvents.push_back({ KeyCode::Unknown, event.Text, false });
				}

				break;

			case InputEventType::FileDrop:

				if (!event.Text.empty())
				{
					deferredFileDrops.push_back(
						{ std::filesystem::path(std::u8string(event.Text.begin(), event.Text.end())), event.Position, event.Window });
				}

				dropHoverPosition = event.Position;
				break;

			case InputEventType::DropHover:
				dropHovering = true;
				dropHoverPosition = event.Position;
				break;

			case InputEventType::DropEnd:
				dropHovering = false;
				break;

			case InputEventType::TextEditing:
				deferredTextCompositionUpdated = true;
				deferredTextComposition = event.Text;
				deferredTextCompositionStart = event.EditStart;
				deferredTextCompositionLength = event.EditLength;
				break;

			case InputEventType::GamepadAdded:
				gamepads.try_emplace(event.Device);
				break;

			case InputEventType::GamepadRemoved:
				gamepads.erase(event.Device);
				gamepadInUse = gamepadInUse == event.Device ? 0 : gamepadInUse;
				break;

			case InputEventType::GamepadButtonDown:
			case InputEventType::GamepadButtonUp:
			{
				auto& gamepad = gamepads[event.Device];
				const size_t index = ToIndex(event.Gamepad);

				if (index > 0 && index < gamepad.Buttons.size())
				{
					gamepad.Buttons[index].Deferred = event.Type == InputEventType::GamepadButtonDown;
					gamepadInUse = event.Device;
				}

				break;
			}

			case InputEventType::GamepadAxisMotion:
			{
				auto& gamepad = gamepads[event.Device];
				const size_t index = ToIndex(event.Axis);

				if (index > 0 && index < gamepad.DeferredAxes.size())
				{
					gamepad.DeferredAxes[index] = std::clamp(event.AxisValue, -1.0f, 1.0f);
					gamepadInUse = std::abs(event.AxisValue) > 0.35f ? event.Device : gamepadInUse; // More than a stick at rest.
				}

				break;
			}
		}
	}

	void InputSystem::ProcessWindowEvent(const Platform::WindowEvent& event)
	{
		using namespace Platform;

		if (event.LogicalSize.Width > 0 && event.LogicalSize.Height > 0)
		{
			windowSize = event.LogicalSize;
		}

		if (event.Type == WindowEventType::FocusGained)
		{
			hasFocus = true;
		}
		else if (event.Type == WindowEventType::FocusLost)
		{
			hasFocus = false;
			ReleaseFocusSensitiveState();
		}
	}

	bool InputSystem::IsKeyDown(Platform::KeyCode key) const
	{
		const size_t index = ToIndex(key);
		return index > 0 && index < keyState.size() && keyState[index].Current;
	}

	bool InputSystem::IsKeyTriggered(Platform::KeyCode key) const
	{
		const size_t index = ToIndex(key);
		return index > 0 && index < keyState.size() && keyState[index].Current && !keyState[index].Previous;
	}

	bool InputSystem::IsKeyReleased(Platform::KeyCode key) const
	{
		const size_t index = ToIndex(key);
		return index > 0 && index < keyState.size() && !keyState[index].Current && keyState[index].Previous;
	}

	bool InputSystem::IsScanCodeDown(Platform::ScanCode scanCode) const
	{
		const size_t index = ToIndex(scanCode);
		return index > 0 && index < scanCodeState.size() && scanCodeState[index].Current;
	}

	bool InputSystem::IsScanCodeTriggered(Platform::ScanCode scanCode) const
	{
		const size_t index = ToIndex(scanCode);
		return index > 0 && index < scanCodeState.size() && scanCodeState[index].Current && !scanCodeState[index].Previous;
	}

	bool InputSystem::IsScanCodeReleased(Platform::ScanCode scanCode) const
	{
		const size_t index = ToIndex(scanCode);
		return index > 0 && index < scanCodeState.size() && !scanCodeState[index].Current && scanCodeState[index].Previous;
	}

	bool InputSystem::IsMouseButtonDown(Platform::MouseButton button) const
	{
		const size_t index = ToIndex(button);
		return index > 0 && index < mouseButtonState.size() && mouseButtonState[index].Current;
	}

	bool InputSystem::IsMouseButtonTriggered(Platform::MouseButton button) const
	{
		const size_t index = ToIndex(button);
		return index > 0 && index < mouseButtonState.size() && mouseButtonState[index].Current && !mouseButtonState[index].Previous;
	}

	bool InputSystem::IsMouseButtonReleased(Platform::MouseButton button) const
	{
		const size_t index = ToIndex(button);
		return index > 0 && index < mouseButtonState.size() && !mouseButtonState[index].Current && mouseButtonState[index].Previous;
	}

	bool InputSystem::IsShiftDown() const
	{
		return IsKeyDown(Platform::KeyCode::LeftShift) || IsKeyDown(Platform::KeyCode::RightShift);
	}

	bool InputSystem::IsControlDown() const
	{
		return IsKeyDown(Platform::KeyCode::LeftControl) || IsKeyDown(Platform::KeyCode::RightControl);
	}

	bool InputSystem::IsAltDown() const
	{
		return IsKeyDown(Platform::KeyCode::LeftAlt) || IsKeyDown(Platform::KeyCode::RightAlt);
	}

	void InputSystem::Rumble(float low, float high, float seconds)
	{
		if (seconds > 0.0f && (low > 0.0f || high > 0.0f))
		{
			rumbles.push_back({ { std::clamp(low, 0.0f, 1.0f), std::clamp(high, 0.0f, 1.0f) }, seconds, seconds });
		}
	}

	InputSystem::RumbleLevel InputSystem::AdvanceRumble(float seconds)
	{
		RumbleLevel level;

		for (RumblePulse& pulse : rumbles)
		{
			const float share = pulse.Left / pulse.Length;
			level.Low = std::max(level.Low, pulse.Level.Low * share);
			level.High = std::max(level.High, pulse.Level.High * share);
			pulse.Left -= seconds;
		}

		std::erase_if(rumbles, [](const RumblePulse& pulse) { return pulse.Left <= 0.0f; });
		return level;
	}

	bool InputSystem::IsGamepadConnected(Platform::InputDeviceId device) const
	{
		return gamepads.contains(device);
	}

	bool InputSystem::IsGamepadButtonDown(Platform::InputDeviceId device, Platform::GamepadButton button) const
	{
		auto it = gamepads.find(device);

		if (it == gamepads.end())
		{
			return false;
		}

		const size_t index = ToIndex(button);
		return index > 0 && index < it->second.Buttons.size() && it->second.Buttons[index].Current;
	}

	bool InputSystem::IsGamepadButtonTriggered(Platform::InputDeviceId device, Platform::GamepadButton button) const
	{
		auto it = gamepads.find(device);

		if (it == gamepads.end())
		{
			return false;
		}

		const size_t index = ToIndex(button);
		return index > 0 && index < it->second.Buttons.size() && it->second.Buttons[index].Current &&
			!it->second.Buttons[index].Previous;
	}

	bool InputSystem::IsGamepadButtonReleased(Platform::InputDeviceId device, Platform::GamepadButton button) const
	{
		auto it = gamepads.find(device);

		if (it == gamepads.end())
		{
			return false;
		}

		const size_t index = ToIndex(button);
		return index > 0 && index < it->second.Buttons.size() && !it->second.Buttons[index].Current &&
			it->second.Buttons[index].Previous;
	}

	float InputSystem::GetGamepadAxis(Platform::InputDeviceId device, Platform::GamepadAxis axis) const
	{
		auto it = gamepads.find(device);

		if (it == gamepads.end())
		{
			return 0.0f;
		}

		const size_t index = ToIndex(axis);
		return index > 0 && index < it->second.Axes.size() ? it->second.Axes[index] : 0.0f;
	}

	bool InputSystem::IsAnyGamepadButtonDown(Platform::GamepadButton button) const
	{
		const size_t index = ToIndex(button);

		if (index == 0 || index >= static_cast<size_t>(Platform::GamepadButton::Count))
		{
			return false;
		}

		for (const auto& [device, gamepad] : gamepads)
		{
			(void)device;

			if (gamepad.Buttons[index].Current)
			{
				return true;
			}
		}

		return false;
	}

	float InputSystem::GetAnyGamepadAxis(Platform::GamepadAxis axis) const
	{
		const size_t index = ToIndex(axis);
		float best = 0.0f;

		if (index == 0 || index >= static_cast<size_t>(Platform::GamepadAxis::Count))
		{
			return best;
		}

		for (const auto& [device, gamepad] : gamepads)
		{
			(void)device;

			if (std::abs(gamepad.Axes[index]) > std::abs(best))
			{
				best = gamepad.Axes[index];
			}
		}

		return best;
	}

	float InputSystem::GetActionValue(InputAction action, const InputMap& map,
		Platform::InputDeviceId gamepadDevice) const
	{
		float value = 0.0f;

		for (const InputBinding& binding : map.GetBindings())
		{
			if (binding.Action != action)
			{
				continue;
			}

			switch (binding.Type)
			{
				case InputBindingType::Key:

					if (IsKeyDown(binding.Key))
					{
						value += binding.Scale;
					}

					break;

				case InputBindingType::ScanCode:

					if (IsScanCodeDown(binding.PhysicalKey))
					{
						value += binding.Scale;
					}

					break;

				case InputBindingType::MouseButton:

					if (IsMouseButtonDown(binding.Mouse))
					{
						value += binding.Scale;
					}

					break;

				case InputBindingType::GamepadButton:

					if (IsGamepadButtonDown(gamepadDevice, binding.Gamepad))
					{
						value += binding.Scale;
					}

					break;

				case InputBindingType::GamepadAxis:
					value += GetGamepadAxis(gamepadDevice, binding.Axis) * binding.Scale;
					break;

				case InputBindingType::MouseWheel:

					if (mouseWheelDelta * binding.Scale > 0.0f)
					{
						value += 1.0f;
					}

					break;
			}
		}

		return std::clamp(value, -1.0f, 1.0f);
	}

	bool InputSystem::IsActionDown(InputAction action, const InputMap& map,
		Platform::InputDeviceId gamepadDevice) const
	{
		return std::abs(GetActionValue(action, map, gamepadDevice)) > 0.0001f;
	}

	void InputSystem::ReleaseFocusSensitiveState()
	{
		for (auto& key : keyState)
		{
			key.Current = false;
			key.Deferred = false;
		}

		for (auto& scanCode : scanCodeState)
		{
			scanCode.Current = false;
			scanCode.Deferred = false;
		}

		for (auto& button : mouseButtonState)
		{
			button.Current = false;
			button.Deferred = false;
		}

		for (auto& [device, gamepad] : gamepads)
		{
			(void)device;

			for (auto& button : gamepad.Buttons)
			{
				button.Current = false;
				button.Deferred = false;
			}

			gamepad.Axes.fill(0.0f);
			gamepad.DeferredAxes.fill(0.0f);
		}

		mouseWheelDelta = 0.0f;
		deferredMouseWheelDelta = 0.0f;
		mouseDelta = {};
		deferredMouseDelta = {};
		textInput.clear();
		deferredTextInput.clear();
		keyPresses.clear();
		deferredKeyPresses.clear();
		textEditEvents.clear();
		deferredTextEditEvents.clear();
		textCompositionUpdated = false;
		deferredTextCompositionUpdated = false;
		textComposition.clear();
		deferredTextComposition.clear();
		textCompositionStart = 0;
		textCompositionLength = 0;
		deferredTextCompositionStart = 0;
		deferredTextCompositionLength = 0;
	}

}
