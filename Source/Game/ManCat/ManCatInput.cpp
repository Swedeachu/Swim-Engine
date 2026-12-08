#include "Game/ManCat/ManCatInput.h"

#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace Game::ManCat
{

	namespace
	{

		using Swim::Platform::GamepadAxis;
		using Swim::Platform::GamepadButton;
		using Swim::Platform::KeyCode;
		using Swim::Platform::MouseButton;

		float Deadzone(float v, float zone)
		{
			const float a = std::abs(v);
			return a <= zone ? 0.0f : std::copysign((a - zone) / (1.0f - zone), v);
		}

		enum Edge : std::size_t
		{
			EdgeSpace,
			EdgeShift,
			EdgeF,
			EdgeLmb,
			EdgeRmb,
			EdgeMmb,
			EdgeV,
			EdgeX,
			EdgeC,
			EdgeE,
			EdgeQ,
			EdgeR,
			EdgeT,
			EdgeH,
			EdgeNum1,
			EdgeNum5 = EdgeNum1 + 4,
			EdgePadA,
			EdgePadB,
			EdgePadX,
			EdgePadY,
			EdgePadRb,
			EdgePadRt,
			EdgePadLeft,
			EdgePadRight,
			EdgePadUp,
			EdgePadDown,
			EdgePadStick,
			EdgeCount
		};

		static_assert(EdgeCount <= 32);

	} // namespace

	Controls ControlReader::Read(const Engine::Scene& scene, float realDt, bool fighting, bool airborne, bool sprinting)
	{
		Controls out;
		time += realDt;
		const auto* input = scene.GetInputSystem();
		const auto* render = scene.GetRenderServices();

		if (!input || (render && render->Ui && render->Ui->GetInputFrame().KeyboardCaptured))
		{
			was.fill(false);
			spaceDown = -1.0f;
			return out;
		}

		const auto key = [&](KeyCode k) { return input->IsKeyDown(k); };
		const auto button = [&](GamepadButton b) { return input->IsAnyGamepadButtonDown(b); };
		const auto axis = [&](GamepadAxis a) { return input->GetAnyGamepadAxis(a); };
		std::array<bool, 32> now{};
		now[EdgeSpace] = key(KeyCode::Space);
		now[EdgeShift] = key(KeyCode::LeftShift) || key(KeyCode::RightShift);
		now[EdgeF] = key(KeyCode::F);
		now[EdgeLmb] = input->IsMouseButtonDown(MouseButton::Left);
		now[EdgeRmb] = input->IsMouseButtonDown(MouseButton::Right);
		now[EdgeMmb] = input->IsMouseButtonDown(MouseButton::Middle);
		now[EdgeV] = key(KeyCode::V);
		now[EdgeX] = key(KeyCode::X);
		now[EdgeC] = key(KeyCode::C);
		now[EdgeE] = key(KeyCode::E);
		now[EdgeQ] = key(KeyCode::Q);
		now[EdgeR] = key(KeyCode::R);
		now[EdgeT] = key(KeyCode::T);
		now[EdgeH] = key(KeyCode::H);
		const KeyCode numbers[5] = { KeyCode::Num1, KeyCode::Num2, KeyCode::Num3, KeyCode::Num4, KeyCode::Num5 };

		for (int i = 0; i < 5; ++i)
		{
			now[EdgeNum1 + std::size_t(i)] = key(numbers[i]);
		}

		const float lx = Deadzone(axis(GamepadAxis::LeftX), 0.18f);
		const float ly = Deadzone(axis(GamepadAxis::LeftY), 0.18f);
		const float rx = Deadzone(axis(GamepadAxis::RightX), 0.14f);
		const float ry = Deadzone(axis(GamepadAxis::RightY), 0.14f);
		const float lt = Deadzone(axis(GamepadAxis::LeftTrigger), 0.1f);
		const float rt = Deadzone(axis(GamepadAxis::RightTrigger), 0.1f);
		const bool lb = button(GamepadButton::LeftShoulder);
		now[EdgePadA] = button(GamepadButton::South);
		now[EdgePadB] = button(GamepadButton::East);
		now[EdgePadX] = button(GamepadButton::West);
		now[EdgePadY] = button(GamepadButton::North);
		now[EdgePadRb] = button(GamepadButton::RightShoulder);
		now[EdgePadRt] = rt > 0.5f;
		now[EdgePadLeft] = button(GamepadButton::DpadLeft);
		now[EdgePadRight] = button(GamepadButton::DpadRight);
		now[EdgePadUp] = button(GamepadButton::DpadUp);
		now[EdgePadDown] = button(GamepadButton::DpadDown);
		now[EdgePadStick] = button(GamepadButton::LeftStick);
		const auto pressed = [&](std::size_t e) { return now[e] && !was[e]; };
		const auto released = [&](std::size_t e) { return !now[e] && was[e]; };

		// Movement.
		glm::vec2 keys((key(KeyCode::D) ? 1.0f : 0.0f) - (key(KeyCode::A) ? 1.0f : 0.0f), (key(KeyCode::W) ? 1.0f : 0.0f) - (key(KeyCode::S) ? 1.0f : 0.0f));
		const glm::vec2 stick(lx, -ly);
		const bool padActive = glm::length(stick) > 0.2f || std::abs(rx) + std::abs(ry) > 0.2f || now[EdgePadA] || now[EdgePadX] || now[EdgePadY] || now[EdgePadB];
		const bool keyActive = glm::length(keys) > 0.0f || now[EdgeLmb] || now[EdgeSpace] || now[EdgeRmb];
		wasPad = padActive ? true : (keyActive ? false : wasPad);
		out.Gamepad = wasPad;
		out.PitchStick = wasPad;
		out.Move = glm::length(keys) > 0.0f ? glm::normalize(keys) : stick;

		if (glm::length(out.Move) > 1.0f)
		{
			out.Move = glm::normalize(out.Move);
		}

		// Camera: mouse pixels and stick rate.
		const auto mouse = input->GetMousePositionDelta();
		out.Look = glm::vec2(mouse.X, -mouse.Y) * 0.0024f * sensitivity + glm::vec2(rx, -ry) * glm::vec2(3.2f, 2.2f) * realDt * sensitivity;

		if (invertY)
		{
			out.Look.y = -out.Look.y;
		}

		// Space / A: hold to run, tap to jump, double tap to boost or vault.
		const bool space = now[EdgeSpace] || (now[EdgePadA] && !lb);
		const bool spaceWas = was[EdgeSpace] || (was[EdgePadA] && !lb);

		if (space && !spaceWas)
		{
			spaceDown = time;

			if (time - lastSpaceTap < 0.3f)
			{
				out.DoubleJump = true;
				lastSpaceTap = -10.0f;
			}
			else
			{
				lastSpaceTap = time;
			}

			// In the air a press glides straight away.
			out.Jump = airborne;
		}

		if (!space && spaceWas && spaceDown >= 0.0f && time - spaceDown < 0.2f && !airborne)
		{
			out.Jump = true;
		}

		out.Run = space && spaceDown >= 0.0f && time - spaceDown >= 0.16f;
		out.JumpHeld = space;

		// Shift / B: slide (running), dive (air), cape stun (fighting).
		const bool padB = pressed(EdgePadB) && !lb;
		// Shift in a fight (not sprinting) is a cape stun; otherwise a slide.
		const bool shiftStun = pressed(EdgeShift) && fighting && !sprinting && !airborne;
		out.Slide = (pressed(EdgeShift) && !shiftStun) || (padB && (sprinting || airborne) && !fighting);
		out.Dive = now[EdgeShift] || (now[EdgePadB] && airborne);
		out.Stun = pressed(EdgeMmb) || pressed(EdgeX) || shiftStun || (padB && fighting && !airborne);
		out.Grapple = pressed(EdgeF) || pressed(EdgePadRb);
		out.GrappleHeld = now[EdgeF] || now[EdgePadRb];

		// Combat.
		const bool aiming = lt > 0.4f;
		out.AimHeld = aiming;
		out.Strike = pressed(EdgeLmb) || (pressed(EdgePadX) && !lb);
		// Right mouse counters (the crit is a strike in rhythm); V too.
		out.Crit = false;
		out.Counter = pressed(EdgeRmb) || pressed(EdgeV) || (pressed(EdgePadY) && !lb);
		out.CatVision = pressed(EdgeC) || pressed(EdgePadStick);
		out.Help = pressed(EdgeH);
		out.CancelAim = pressed(EdgeRmb);

		// Specials: E Q R T, or LB with a face button.
		if (pressed(EdgeE) || (lb && pressed(EdgePadX)))
		{
			out.Special = 1;
		}
		else if (pressed(EdgeQ) || (lb && pressed(EdgePadY)))
		{
			out.Special = 2;
		}
		else if (pressed(EdgeR) || (lb && pressed(EdgePadA)))
		{
			out.Special = 3;
		}
		else if (pressed(EdgeT) || (lb && pressed(EdgePadB)))
		{
			out.Special = 4;
		}

		// Gadgets: a press aims, a double tap quickfires.
		for (int i = 0; i < 5; ++i)
		{
			if (pressed(EdgeNum1 + std::size_t(i)))
			{
				if (time - lastGadget[std::size_t(i)] < 0.3f)
				{
					out.QuickGadget = i + 1;
					lastGadget[std::size_t(i)] = -10.0f;
				}
				else
				{
					out.Gadget = i + 1;
					lastGadget[std::size_t(i)] = time;
				}
			}
		}

		// The wheel steps through the gadgets (down: the next one).
		if (const float wheel = input->GetMouseScrollDelta(); std::abs(wheel) > 0.01f)
		{
			out.Cycle = wheel < 0.0f ? 1 : -1;
		}

		if (pressed(EdgePadLeft))
		{
			padGadget = padGadget == 1 ? 5 : padGadget - 1;
			out.Gadget = -padGadget; // Negative: select without aiming.
		}

		if (pressed(EdgePadRight) || pressed(EdgePadUp) || pressed(EdgePadDown))
		{
			padGadget = pressed(EdgePadUp) ? 1 : (pressed(EdgePadDown) ? 4 : (padGadget % 5) + 1);
			out.Gadget = -padGadget;
		}

		if (pressed(EdgePadRt))
		{
			if (aiming)
			{
				out.Fire = true;
			}
			else
			{
				out.QuickGadget = padGadget;
			}
		}

		if (out.Strike && !out.Gamepad)
		{
			out.Fire = true; // While aiming, the left button fires.
		}

		out.Any = out.Strike || out.Crit || out.Counter || out.Jump || out.Grapple || out.Gadget != 0 || out.QuickGadget != 0 || out.Cycle != 0 || out.Special != 0 ||
				  pressed(EdgePadA) || pressed(EdgeSpace) || out.Stun;
		was = now;
		(void)released;
		(void)lastRight;
		return out;
	}

} // namespace Game::ManCat
