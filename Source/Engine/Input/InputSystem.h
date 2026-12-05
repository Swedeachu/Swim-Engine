#pragma once

#include "InputMap.h"
#include "Engine/Platform/InputTypes.h"
#include "Engine/Platform/WindowEvents.h"
#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Swim::Input
{

	// One key press (Text empty) or one committed text string, in event order.
	struct TextEditEvent
	{
		Platform::KeyCode Key = Platform::KeyCode::Unknown;
		std::string Text;
		bool Repeat = false;
	};

	// A file dropped on the window from the operating system (Explorer, Finder, a file manager).
	struct FileDrop
	{
		std::filesystem::path Path;
		Platform::Float2 Position{}; // Where it landed, in window coordinates (as the mouse position).
		Platform::WindowId Window = 0;
	};

	class InputSystem
	{

	public:

		void Reset();

		// Publish once after event pumping, before fixed/update consumers read this frame.
		void AdvanceFrame();

		void ProcessInputEvent(const Platform::InputEvent& event);

		void ProcessWindowEvent(const Platform::WindowEvent& event);

		bool IsKeyDown(Platform::KeyCode key) const;

		bool IsKeyTriggered(Platform::KeyCode key) const;

		bool IsKeyReleased(Platform::KeyCode key) const;

		bool IsScanCodeDown(Platform::ScanCode scanCode) const;

		bool IsScanCodeTriggered(Platform::ScanCode scanCode) const;

		bool IsScanCodeReleased(Platform::ScanCode scanCode) const;

		bool IsMouseButtonDown(Platform::MouseButton button) const;

		bool IsMouseButtonTriggered(Platform::MouseButton button) const;

		bool IsMouseButtonReleased(Platform::MouseButton button) const;

		bool IsShiftDown() const;

		bool IsControlDown() const;

		bool IsAltDown() const;

		float GetMouseScrollDelta() const { return mouseWheelDelta; }

		Platform::Float2 GetMousePosition() const { return mousePosition; }

		Platform::Float2 GetMousePositionDelta() const { return mouseDelta; }

		bool HasFocus() const { return hasFocus; }

		// The pointer shape the application wants over the window; the engine applies it once
		// per frame after the update (Window::SetCursorShape skips repeats). Set it every frame
		// while hovering something with a shape, Arrow otherwise.
		// The request stays until changed: a shape set on hover or drag start must be set back
		// (Arrow) when it ends. Setting a shape drops any image request.
		void SetCursorShape(Platform::CursorShape shape)
		{
			cursorShape = shape;
			cursorImage.reset();
		}

		Platform::CursorShape GetCursorShape() const { return cursorShape; }

		// A custom pointer image instead of the shape (tool cursors), applied the same way;
		// the window caches one OS cursor per distinct image. Null returns to the shape. Keep
		// the image alive and pass the same one each frame.
		void SetCursorImage(std::shared_ptr<const Platform::CursorImage> image) { cursorImage = std::move(image); }

		const std::shared_ptr<const Platform::CursorImage>& GetCursorImage() const { return cursorImage; }

		Platform::Extent2D GetWindowSize() const { return windowSize; }

		const std::vector<std::string>& GetTextInput() const { return textInput; }

		// Every key press of the frame in event order, including operating-system key
		// repeats (IsKeyTriggered reports only the first press). For text editing.
		const std::vector<Platform::KeyCode>& GetKeyPresses() const { return keyPresses; }

		// Key presses and committed text interleaved in event order (typing "ab" and
		// pressing Left in one frame must not move the caret before the text arrives).
		const std::vector<TextEditEvent>& GetTextEditEvents() const { return textEditEvents; }

		// True when the platform reported an IME composition update this frame; the
		// composition (possibly empty, which ends it) is then GetTextComposition().
		bool HasTextCompositionUpdate() const { return textCompositionUpdated; }

		const std::string& GetTextComposition() const { return textComposition; }

		int GetTextCompositionStart() const { return textCompositionStart; }

		int GetTextCompositionLength() const { return textCompositionLength; }

		// The files dropped on the window this frame, in drop order (several files dropped
		// together share one position).
		const std::vector<FileDrop>& GetFileDrops() const { return fileDrops; }

		// True while a drag from another application is over the window; GetDropHoverPosition()
		// is then where the pointer is (for a drop highlight).
		bool IsDropHovering() const { return dropHovering; }

		Platform::Float2 GetDropHoverPosition() const { return dropHoverPosition; }

		bool IsGamepadConnected(Platform::InputDeviceId device) const;

		bool IsGamepadButtonDown(Platform::InputDeviceId device, Platform::GamepadButton button) const;

		bool IsGamepadButtonTriggered(Platform::InputDeviceId device, Platform::GamepadButton button) const;

		bool IsGamepadButtonReleased(Platform::InputDeviceId device, Platform::GamepadButton button) const;

		float GetGamepadAxis(Platform::InputDeviceId device, Platform::GamepadAxis axis) const;

		// Across every connected gamepad (single-player games that accept any pad).
		bool IsAnyGamepadButtonDown(Platform::GamepadButton button) const;

		// The value with the largest magnitude across every connected gamepad.
		float GetAnyGamepadAxis(Platform::GamepadAxis axis) const;

		float GetActionValue(InputAction action, const InputMap& map,
			Platform::InputDeviceId gamepadDevice = 0) const;

		bool IsActionDown(InputAction action, const InputMap& map,
			Platform::InputDeviceId gamepadDevice = 0) const;

	private:
	  Platform::CursorShape cursorShape = Platform::CursorShape::Arrow;
	  std::shared_ptr<const Platform::CursorImage> cursorImage;

	  void ProcessKeyEvent(const Platform::InputEvent& event);

	  struct ButtonState
	  {
		  bool Current = false;
		  bool Previous = false;
		  bool Deferred = false;
		};

		struct GamepadState
		{
			std::array<ButtonState, static_cast<size_t>(Platform::GamepadButton::Count)> Buttons{};
			std::array<float, static_cast<size_t>(Platform::GamepadAxis::Count)> Axes{};
			std::array<float, static_cast<size_t>(Platform::GamepadAxis::Count)> DeferredAxes{};
		};

		template<typename T, size_t N>
		static void AdvanceButtonStates(std::array<T, N>& states)
		{
			for (auto& state : states)
			{
				state.Previous = state.Current;
				state.Current = state.Deferred;
			}
		}

		void ReleaseFocusSensitiveState();

		std::array<ButtonState, static_cast<size_t>(Platform::KeyCode::Count)> keyState{};
		std::array<ButtonState, static_cast<size_t>(Platform::ScanCode::Count)> scanCodeState{};
		std::array<ButtonState, static_cast<size_t>(Platform::MouseButton::Count)> mouseButtonState{};
		std::unordered_map<Platform::InputDeviceId, GamepadState> gamepads;

		bool hasFocus = true;
		Platform::Extent2D windowSize{};

		float mouseWheelDelta = 0.0f;
		float deferredMouseWheelDelta = 0.0f;
		Platform::Float2 mousePosition{};
		Platform::Float2 mouseDelta{};
		Platform::Float2 deferredMouseDelta{};

		std::vector<std::string> textInput;
		std::vector<std::string> deferredTextInput;
		std::vector<Platform::KeyCode> keyPresses;
		std::vector<Platform::KeyCode> deferredKeyPresses;
		std::vector<TextEditEvent> textEditEvents;
		std::vector<TextEditEvent> deferredTextEditEvents;
		bool textCompositionUpdated = false;
		bool deferredTextCompositionUpdated = false;
		std::string textComposition;
		std::string deferredTextComposition;
		int textCompositionStart = 0;
		int textCompositionLength = 0;
		int deferredTextCompositionStart = 0;
		int deferredTextCompositionLength = 0;
		std::vector<FileDrop> fileDrops;
		std::vector<FileDrop> deferredFileDrops;
		bool dropHovering = false;
		Platform::Float2 dropHoverPosition{};
	};

}
