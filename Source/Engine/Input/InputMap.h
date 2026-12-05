#pragma once

#include "Engine/Platform/InputTypes.h"
#include <cstdint>
#include <vector>

namespace Swim::Input
{

	using InputAction = uint32_t;

	enum class InputBindingType : uint8_t
	{
		Key,
		ScanCode,
		MouseButton,
		GamepadButton,
		GamepadAxis,
		// Vertical wheel: Scale > 0 = up, < 0 = down; active for the frame it scrolls.
		MouseWheel
	};

	// Modifier keys a binding needs held (either side), as a bit set. A binding with
	// modifiers matches only while exactly those are held. One without matches whatever is
	// held, except while a live binding of the same input with held modifiers takes it that
	// frame (Ctrl+Z wins over Z).
	namespace InputModifier
	{
		inline constexpr uint8_t None = 0;
		inline constexpr uint8_t Ctrl = 1;
		inline constexpr uint8_t Shift = 2;
		inline constexpr uint8_t Alt = 4;
		inline constexpr uint8_t Super = 8;
	} // namespace InputModifier

	struct InputBinding
	{
		InputAction Action = 0;
		InputBindingType Type = InputBindingType::Key;
		Platform::KeyCode Key = Platform::KeyCode::Unknown;
		Platform::ScanCode PhysicalKey = Platform::ScanCode::Unknown;
		Platform::MouseButton Mouse = Platform::MouseButton::Unknown;
		Platform::GamepadButton Gamepad = Platform::GamepadButton::Unknown;
		Platform::GamepadAxis Axis = Platform::GamepadAxis::Unknown;
		float Scale = 1.0f;
		uint8_t Modifiers = InputModifier::None;
	};

	class InputMap
	{

	public:

		void AddBinding(const InputBinding& binding) { bindings.push_back(binding); }

		void Clear() { bindings.clear(); }

		const std::vector<InputBinding>& GetBindings() const { return bindings; }

	private:

		std::vector<InputBinding> bindings;

	};

}
