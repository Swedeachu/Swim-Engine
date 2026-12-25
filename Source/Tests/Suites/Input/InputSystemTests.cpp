#include "Engine/Input/ActionMap.h"
#include "Engine/Input/InputNames.h"
#include "Engine/Input/InputSystem.h"
#include "Tests/Framework/Test.h"

SWIM_TEST("Input.InputSystem", "WindowResizeUpdatesLogicalSize")
{
	Swim::Input::InputSystem input;
	input.Reset();

	Swim::Platform::WindowEvent sizeEvent{};
	sizeEvent.Type = Swim::Platform::WindowEventType::Resized;
	sizeEvent.LogicalSize = { 1280, 720 };
	input.ProcessWindowEvent(sizeEvent);

	SWIM_CHECK_EQUAL(input.GetWindowSize().Width, 1280);
	SWIM_CHECK_EQUAL(input.GetWindowSize().Height, 720);
}

SWIM_TEST("Input.InputSystem", "KeyAndScanCodeEdgeStates")
{
	using namespace Swim;

	Input::InputSystem input;
	input.Reset();

	Platform::InputEvent keyDown{};
	keyDown.Type = Platform::InputEventType::KeyDown;
	keyDown.Key = Platform::KeyCode::W;
	keyDown.PhysicalKey = Platform::ScanCode::W;
	input.ProcessInputEvent(keyDown);
	input.AdvanceFrame();

	SWIM_CHECK(input.IsKeyDown(Platform::KeyCode::W));
	SWIM_CHECK(input.IsKeyTriggered(Platform::KeyCode::W));
	SWIM_CHECK(input.IsScanCodeDown(Platform::ScanCode::W));
	SWIM_CHECK(input.IsScanCodeTriggered(Platform::ScanCode::W));

	// A held key stays down but is only "triggered" on the frame it arrived.
	input.AdvanceFrame();
	SWIM_CHECK(input.IsKeyDown(Platform::KeyCode::W));
	SWIM_CHECK(!input.IsKeyTriggered(Platform::KeyCode::W));

	Platform::InputEvent keyUp = keyDown;
	keyUp.Type = Platform::InputEventType::KeyUp;
	input.ProcessInputEvent(keyUp);
	input.AdvanceFrame();
	SWIM_CHECK(!input.IsKeyDown(Platform::KeyCode::W));
	SWIM_CHECK(input.IsKeyReleased(Platform::KeyCode::W));
}

SWIM_TEST("Input.InputSystem", "MousePositionAndDelta")
{
	using namespace Swim;

	Input::InputSystem input;
	input.Reset();

	Platform::InputEvent mouseMove{};
	mouseMove.Type = Platform::InputEventType::MouseMove;
	mouseMove.Position = { 400.0f, 300.0f };
	mouseMove.Delta = { 2.0f, -4.0f };
	input.ProcessInputEvent(mouseMove);
	input.AdvanceFrame();

	SWIM_CHECK_EQUAL(input.GetMousePosition().X, 400.0f);
	SWIM_CHECK_EQUAL(input.GetMousePositionDelta().X, 2.0f);
	SWIM_CHECK_EQUAL(input.GetMousePositionDelta().Y, -4.0f);
}

SWIM_TEST("Input.InputSystem", "GamepadAxisFeedsActionMaps")
{
	using namespace Swim;

	Input::InputSystem input;
	input.Reset();

	Platform::InputEvent gamepadAdded{};
	gamepadAdded.Type = Platform::InputEventType::GamepadAdded;
	gamepadAdded.Device = 7;
	input.ProcessInputEvent(gamepadAdded);

	Platform::InputEvent axis{};
	axis.Type = Platform::InputEventType::GamepadAxisMotion;
	axis.Device = 7;
	axis.Axis = Platform::GamepadAxis::LeftX;
	axis.AxisValue = 0.75f;
	input.ProcessInputEvent(axis);
	input.AdvanceFrame();

	SWIM_CHECK(input.IsGamepadConnected(7));
	SWIM_CHECK_NEAR(input.GetGamepadAxis(7, Platform::GamepadAxis::LeftX), 0.75f, 0.0001f);

	Input::InputMap movement;
	Input::InputBinding movementAxis{};
	movementAxis.Action = 1;
	movementAxis.Type = Input::InputBindingType::GamepadAxis;
	movementAxis.Axis = Platform::GamepadAxis::LeftX;
	movement.AddBinding(movementAxis);
	SWIM_CHECK_NEAR(input.GetActionValue(1, movement, 7), 0.75f, 0.0001f);
}

SWIM_TEST("Input.InputSystem", "FocusLossClearsLiveState")
{
	using namespace Swim;

	Input::InputSystem input;
	input.Reset();

	Platform::InputEvent gamepadAdded{};
	gamepadAdded.Type = Platform::InputEventType::GamepadAdded;
	gamepadAdded.Device = 7;
	input.ProcessInputEvent(gamepadAdded);

	Platform::InputEvent axis{};
	axis.Type = Platform::InputEventType::GamepadAxisMotion;
	axis.Device = 7;
	axis.Axis = Platform::GamepadAxis::LeftX;
	axis.AxisValue = 0.75f;
	input.ProcessInputEvent(axis);
	input.AdvanceFrame();

	Platform::WindowEvent focusLost{};
	focusLost.Type = Platform::WindowEventType::FocusLost;
	input.ProcessWindowEvent(focusLost);

	SWIM_CHECK(!input.HasFocus());
	SWIM_CHECK_EQUAL(input.GetGamepadAxis(7, Platform::GamepadAxis::LeftX), 0.0f);
}

SWIM_TEST("Input.ActionMap", "LookCurveReplacesTheDefaultScaling")
{
	using namespace Swim;

	Input::InputSystem input;
	input.Reset();
	Platform::InputEvent mouseMove{};
	mouseMove.Type = Platform::InputEventType::MouseMove;
	mouseMove.Delta = { 10.0f, -4.0f };
	input.ProcessInputEvent(mouseMove);
	input.AdvanceFrame();

	Input::ActionMap actions;
	actions.SetMouseSensitivity(0.5f);
	actions.SetLookSetting(80.0f);
	actions.Update(input);
	SWIM_CHECK_EQUAL(actions.GetLookDelta().X, 5.0f);
	SWIM_CHECK_EQUAL(actions.GetRawMouseDelta().X, 10.0f);

	float seenSetting = 0.0f;
	actions.SetLookCurve(
		[&](Platform::Float2 counts, float setting)
		{
			seenSetting = setting;
			return Platform::Float2{ counts.X * 0.15f, counts.Y * 0.15f };
		});
	actions.SetInvertMouseY(true);
	const auto look = actions.GetLookDelta();
	SWIM_CHECK_NEAR(look.X, 1.5f, 1.0e-6f);
	SWIM_CHECK_NEAR(look.Y, 0.6f, 1.0e-6f); // Inversion applies after the curve.
	SWIM_CHECK_EQUAL(seenSetting, 80.0f);

	actions.SetLookCurve({});
	SWIM_CHECK_EQUAL(actions.GetLookDelta().X, 5.0f);
}

SWIM_TEST("Input.InputSystem", "CursorShapeRequestStaysUntilChangedAndResets")
{
	using Swim::Platform::CursorShape;
	Swim::Input::InputSystem input;
	input.Reset();
	SWIM_CHECK(input.GetCursorShape() == CursorShape::Arrow);

	// A splitter hovered: the request holds across frames until the UI sets Arrow again.
	input.SetCursorShape(CursorShape::ResizeHorizontal);
	input.AdvanceFrame();
	SWIM_CHECK(input.GetCursorShape() == CursorShape::ResizeHorizontal);
	input.SetCursorShape(CursorShape::Arrow);
	SWIM_CHECK(input.GetCursorShape() == CursorShape::Arrow);
	input.SetCursorShape(CursorShape::IBeam);
	input.Reset();
	SWIM_CHECK(input.GetCursorShape() == CursorShape::Arrow);
}

SWIM_TEST("Input.InputSystem", "RumbleFadesAndGoesToTheGamepadInUse")
{
	using namespace Swim::Platform;
	Swim::Input::InputSystem input;
	input.Reset();
	SWIM_CHECK(input.AdvanceRumble(0.1f).Low == 0.0f);

	input.Rumble(1.0f, 0.5f, 0.4f);
	input.Rumble(0.2f, 0.9f, 0.1f); // Beside it: of each motor the strongest is felt.
	auto level = input.AdvanceRumble(0.2f);
	SWIM_CHECK_NEAR(level.Low, 1.0f, 1.0e-5f);
	SWIM_CHECK_NEAR(level.High, 0.9f, 1.0e-5f);
	level = input.AdvanceRumble(0.3f);
	SWIM_CHECK_NEAR(level.Low, 0.5f, 1.0e-5f);
	SWIM_CHECK_NEAR(level.High, 0.25f, 1.0e-5f);
	SWIM_CHECK(input.AdvanceRumble(0.1f).Low == 0.0f);

	InputEvent event;
	event.Type = InputEventType::GamepadButtonDown;
	event.Device = 7;
	event.Gamepad = GamepadButton::South;
	input.ProcessInputEvent(event);
	SWIM_CHECK(input.GetGamepadInUse() == 7);

	// Whoever follows it (a game in the editor) has the same one in hand, but its own shaking.
	input.Rumble(1.0f, 1.0f, 1.0f);
	Swim::Input::InputSystem game;
	Swim::Input::InputSystem::Pass pass;
	pass.Gamepads = true;
	game.Follow(input, pass);
	SWIM_CHECK(game.GetGamepadInUse() == 7);
	SWIM_CHECK(game.AdvanceRumble(0.1f).Low == 0.0f);

	event = {};
	event.Type = InputEventType::KeyDown;
	event.Key = KeyCode::W;
	input.ProcessInputEvent(event);
	SWIM_CHECK(input.GetGamepadInUse() == 0);
}

SWIM_TEST("Input.InputSystem", "CursorImageRequestYieldsToShapesAndResets")
{
	using Swim::Platform::CursorShape;
	Swim::Input::InputSystem input;
	input.Reset();
	auto razor = std::make_shared<Swim::Platform::CursorImage>();
	razor->Width = 2;
	razor->Height = 2;
	razor->Rgba.assign(16, 255);
	input.SetCursorImage(razor);
	input.AdvanceFrame();
	SWIM_CHECK(input.GetCursorImage() == razor);
	input.SetCursorShape(CursorShape::Hand); // A shape replaces the image.
	SWIM_CHECK(!input.GetCursorImage() && input.GetCursorShape() == CursorShape::Hand);
	input.SetCursorImage(razor);
	input.Reset();
	SWIM_CHECK(!input.GetCursorImage() && input.GetCursorShape() == CursorShape::Arrow);
}

SWIM_TEST("Input.ActionMap", "ChordsWinOverPlainKeysAndBindingsRoundTripAsJson")
{
	using namespace Swim;
	using Platform::ScanCode;

	Input::InputSystem input;
	input.Reset();
	const auto key = [&input](ScanCode code, bool down)
	{
		Platform::InputEvent event{};
		event.Type = down ? Platform::InputEventType::KeyDown : Platform::InputEventType::KeyUp;
		event.PhysicalKey = code;
		input.ProcessInputEvent(event);
	};
	const auto parse = [](const char* text)
	{
		Input::InputBinding binding;
		SWIM_REQUIRE(Input::ParseBinding(text, binding));
		return binding;
	};

	Input::ActionMap actions;
	const auto zoom = actions.RegisterAction({ "zoom_tool", "", "", 0, { parse("Z") } });
	const auto undo = actions.RegisterAction({ "undo", "", "", 0, { parse("Ctrl+Z") } });
	const auto redo = actions.RegisterAction({ "redo", "", "", 0, { parse("ctrl+shift+z") } });
	SWIM_CHECK(Input::FormatBinding(actions.GetBindings(redo)[0]) == "Ctrl+Shift+Z");
	SWIM_CHECK(actions.FindAllConflicts().empty()); // Same key, different modifiers.

	// Ctrl+Z fires undo alone; Ctrl+Shift+Z fires redo alone; Z alone is the tool.
	actions.Update(input); // Live before anything is held.
	key(ScanCode::LeftControl, true);
	key(ScanCode::Z, true);
	input.AdvanceFrame();
	actions.Update(input);
	SWIM_CHECK(actions.WasPressed(undo) && !actions.IsDown(zoom) && !actions.IsDown(redo));
	key(ScanCode::LeftShift, true);
	input.AdvanceFrame();
	actions.Update(input);
	SWIM_CHECK(actions.IsDown(redo) && !actions.IsDown(undo) && !actions.IsDown(zoom));
	key(ScanCode::LeftControl, false);
	key(ScanCode::LeftShift, false);
	input.AdvanceFrame();
	actions.Update(input);
	SWIM_CHECK(actions.IsDown(zoom) && !actions.IsDown(undo));

	// Rebinding into a clash is reported; JSON keeps only the changes and restores them.
	actions.SetBindings(zoom, { parse("Ctrl+Z") });
	const auto conflicts = actions.FindAllConflicts();
	SWIM_REQUIRE(conflicts.size() == 1);
	SWIM_CHECK(conflicts[0].First == zoom && conflicts[0].Second == undo);
	const std::string saved = actions.SaveBindingsJson();
	actions.ResetAllBindings();
	SWIM_CHECK(actions.HasDefaultBindings(zoom));
	SWIM_CHECK(actions.LoadBindingsJson(saved));
	SWIM_CHECK(!actions.HasDefaultBindings(zoom) && actions.HasDefaultBindings(undo));
	SWIM_CHECK(Input::FormatBinding(actions.GetBindings(zoom)[0]) == "Ctrl+Z");
	SWIM_CHECK(!actions.LoadBindingsJson("{\"bindings\": {\"zoom_tool\": [\"Nope+Q\"]}}") && actions.GetBindings(zoom).empty());
}

SWIM_TEST("Input.InputSystem", "FileDropsArriveForOneFrame")
{
	using namespace Swim;

	Input::InputSystem input;
	input.Reset();

	Platform::InputEvent hover{};
	hover.Type = Platform::InputEventType::DropHover;
	hover.Position = { 120.0f, 80.0f };
	input.ProcessInputEvent(hover);
	SWIM_CHECK(input.IsDropHovering());

	Platform::InputEvent drop = hover;
	drop.Type = Platform::InputEventType::FileDrop;
	drop.Text = "C:/media/clip \xC3\xA9.png";
	input.ProcessInputEvent(drop);
	Platform::InputEvent end{};
	end.Type = Platform::InputEventType::DropEnd;
	input.ProcessInputEvent(end);
	input.AdvanceFrame();

	SWIM_CHECK(!input.IsDropHovering());
	SWIM_CHECK_EQUAL(input.GetFileDrops().size(), std::size_t(1));
	SWIM_CHECK(input.GetFileDrops()[0].Path.filename().u8string() == u8"clip \u00e9.png");
	SWIM_CHECK_EQUAL(input.GetFileDrops()[0].Position.X, 120.0f);

	input.AdvanceFrame();
	SWIM_CHECK(input.GetFileDrops().empty());
}

// A game in a panel of the editor: it has what the editor has, as far as it is let through.
SWIM_TEST("Input.InputSystem", "FollowLetsThroughOnlyWhatItIsTold")
{
	using namespace Swim;

	Input::InputSystem editor;
	Input::InputSystem game;
	editor.Reset();
	game.Reset();
	const auto key = [&](Platform::KeyCode code, bool down)
	{
		Platform::InputEvent event{};
		event.Type = down ? Platform::InputEventType::KeyDown : Platform::InputEventType::KeyUp;
		event.Key = code;
		editor.ProcessInputEvent(event);
	};
	Input::InputSystem::Pass pass;
	const auto frame = [&]
	{
		editor.AdvanceFrame();
		game.Follow(editor, pass);
	};

	key(Platform::KeyCode::W, true);
	frame();
	SWIM_CHECK(!game.IsKeyDown(Platform::KeyCode::W));

	// Held since before the game had the keys: not a press of its own.
	pass.Keys = true;
	frame();
	SWIM_CHECK(!game.IsKeyDown(Platform::KeyCode::W));
	key(Platform::KeyCode::W, false);
	frame();
	key(Platform::KeyCode::W, true);
	frame();
	SWIM_CHECK(game.IsKeyDown(Platform::KeyCode::W));
	SWIM_CHECK(game.IsKeyTriggered(Platform::KeyCode::W));
	frame();
	SWIM_CHECK(game.IsKeyDown(Platform::KeyCode::W));
	SWIM_CHECK(!game.IsKeyTriggered(Platform::KeyCode::W));

	pass.Withheld = { Platform::KeyCode::F11 };
	key(Platform::KeyCode::F11, true);
	frame();
	SWIM_CHECK(!game.IsKeyDown(Platform::KeyCode::F11));

	// Taken away: let go.
	pass.Keys = false;
	frame();
	SWIM_CHECK(!game.IsKeyDown(Platform::KeyCode::W));
	SWIM_CHECK(editor.IsKeyDown(Platform::KeyCode::W));
}
