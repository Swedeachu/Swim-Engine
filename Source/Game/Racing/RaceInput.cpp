#include "Game/Racing/RaceInput.h"

#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace Game::Racing
{

	namespace
	{

		using Swim::Platform::GamepadAxis;
		using Swim::Platform::GamepadButton;
		using Swim::Platform::KeyCode;

		float Deadzone(float v, float zone)
		{
			const float a = std::abs(v);
			return a <= zone ? 0.0f : std::copysign((a - zone) / (1.0f - zone), v);
		}

	} // namespace

	void RaceInput::Poll(const Engine::Scene& scene, float realDt)
	{
		drive = {};
		camera = {};
		pressed.fill(false);
		any = false;
		const auto* input = scene.GetInputSystem();
		const auto* render = scene.GetRenderServices();

		if (!input || (render && render->Ui && render->Ui->GetInputFrame().KeyboardCaptured))
		{
			down.fill(false);
			return;
		}

		const auto key = [&](KeyCode k) { return input->IsKeyDown(k); };
		const auto button = [&](GamepadButton b) { return input->IsAnyGamepadButtonDown(b); };
		const auto axis = [&](GamepadAxis a) { return input->GetAnyGamepadAxis(a); };

		const float lx = Deadzone(axis(GamepadAxis::LeftX), 0.16f);
		const float ly = Deadzone(axis(GamepadAxis::LeftY), 0.3f);
		const float rx = Deadzone(axis(GamepadAxis::RightX), 0.2f);
		const float ry = Deadzone(axis(GamepadAxis::RightY), 0.2f);
		const float lt = Deadzone(axis(GamepadAxis::LeftTrigger), 0.06f);
		const float rt = Deadzone(axis(GamepadAxis::RightTrigger), 0.06f);

		// --- Driving. ---------------------------------------------------------------------------
		const bool keyGas = key(KeyCode::W) || key(KeyCode::Up);
		const bool keyBrake = key(KeyCode::S) || key(KeyCode::Down);
		const float keySteer = (key(KeyCode::D) || key(KeyCode::Right) ? 1.0f : 0.0f) - (key(KeyCode::A) || key(KeyCode::Left) ? 1.0f : 0.0f);
		const float padSteer = std::clamp(lx + (button(GamepadButton::DpadRight) ? 1.0f : 0.0f) - (button(GamepadButton::DpadLeft) ? 1.0f : 0.0f), -1.0f, 1.0f);
		// A is both "go" (when the triggers are idle, as asked for) and boost while RT is down.
		const bool padA = button(GamepadButton::South);
		const bool padB = button(GamepadButton::East);
		drive.Throttle = std::max({ keyGas ? 1.0f : 0.0f, rt, padA && rt < 0.1f ? 1.0f : 0.0f });
		// LT skips the song (below), so braking is B (and S on the keyboard).
		drive.Brake = std::max({ keyBrake ? 1.0f : 0.0f, padB ? 1.0f : 0.0f });
		// Steering response: a gentle curve near the middle of the stick, full lock at the edge.
		const float curved = std::copysign(std::pow(std::abs(padSteer), 1.5f), padSteer);
		drive.Steer = std::abs(keySteer) > 0.0f ? keySteer : curved;
		drive.Drift = key(KeyCode::LeftShift) || key(KeyCode::RightShift) || button(GamepadButton::West);
		// The bumpers change songs (LB back, RB forward), so boost is A (with RT down) and Space.
		drive.Boost = key(KeyCode::Space) || (padA && rt >= 0.1f);

		// --- Camera. ----------------------------------------------------------------------------
		// The mouse only clicks the menus; in the race the keyboard (or a pad) does everything.
		camera.Look = glm::vec2(rx, ry);
		camera.LookBack = key(KeyCode::Q) || button(GamepadButton::RightStick);

		// Right mouse button held: drag to turn the crash camera (pixels this frame).
		if (input->IsMouseButtonDown(Swim::Platform::MouseButton::Right))
		{
			const auto delta = input->GetMousePositionDelta();
			camera.Drag = glm::vec2(delta.X, delta.Y);
		}

		// --- Buttons with edges. ---------------------------------------------------------------
		std::array<bool, static_cast<std::size_t>(Pad::Count)> now{};
		const auto set = [&](Pad pad, bool value) { now[static_cast<std::size_t>(pad)] = value; };
		set(Pad::Up, key(KeyCode::Up) || key(KeyCode::W) || button(GamepadButton::DpadUp) || ly < -0.5f);
		set(Pad::Down, key(KeyCode::Down) || key(KeyCode::S) || button(GamepadButton::DpadDown) || ly > 0.5f);
		set(Pad::Left, key(KeyCode::Left) || key(KeyCode::A) || button(GamepadButton::DpadLeft) || lx < -0.5f);
		set(Pad::Right, key(KeyCode::Right) || key(KeyCode::D) || button(GamepadButton::DpadRight) || lx > 0.5f);
		set(Pad::Confirm, key(KeyCode::Enter) || key(KeyCode::Space) || padA);
		set(Pad::Back, key(KeyCode::Backspace) || padB);
		set(Pad::SongPrev, key(KeyCode::PageUp) || button(GamepadButton::LeftShoulder));
		set(Pad::Skip, key(KeyCode::Tab) || key(KeyCode::PageDown) || button(GamepadButton::RightShoulder) || button(GamepadButton::North) || lt > 0.5f);
		set(Pad::Pause, button(GamepadButton::Start));
		set(Pad::View, key(KeyCode::C) || button(GamepadButton::Back));
		set(Pad::Detonate, key(KeyCode::B) || padB);
		set(Pad::Respawn, key(KeyCode::Y) || key(KeyCode::R) || button(GamepadButton::North));

		for (std::size_t i = 0; i < now.size(); ++i)
		{
			const bool directional = i <= static_cast<std::size_t>(Pad::Right);

			if (now[i] && !down[i])
			{
				pressed[i] = true;
				held[i] = 0.0f;
				any = true;
			}
			else if (now[i] && directional)
			{
				// Auto-repeat after a pause.
				const float before = held[i];
				held[i] += realDt;
				const float delay = 0.38f;
				const float rate = 0.085f;

				if (held[i] > delay && std::floor((held[i] - delay) / rate) != std::floor(std::max(before - delay, -rate) / rate))
				{
					pressed[i] = true;
				}
			}

			down[i] = now[i];
		}

		camera.CycleView = pressed[static_cast<std::size_t>(Pad::View)];
		gamepad = gamepad ? !(keyGas || keyBrake || keySteer != 0.0f)
						  : (std::abs(lx) > 0.3f || rt > 0.2f || padA || padB);
		any = any || drive.Throttle > 0.0f;
	}

} // namespace Game::Racing
