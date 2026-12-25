#pragma once

#include "Sim/Match.h"
#include "StrikersBindings.h"
#include "Engine/Input/PressRepeat.h"

#include <array>
#include <cstdint>
#include <string>

namespace Engine
{
	class Scene;
} // namespace Engine

// Keyboard, mouse and gamepads for Super Strikers, read the same way in the menus and in a match.
// What does what in a match is in CurrentBindings() and can be changed; the usual keys are in
// StrikersBindings.cpp. The menus have their own that stay: d-pad, left stick, arrows or WASD;
// A / Enter / Space; B / Escape / Backspace; LB RB / Q E pages.
namespace SuperStrikers
{

	enum class Pad : std::uint8_t
	{
		Up,
		Down,
		Left,
		Right,
		Confirm,
		Back,
		PageLeft,
		PageRight,
		Extra, // X / R: reset, random.
		More,  // Y / T.
		Pause,
		Song,
		Count
	};

	// Things with a prompt.
	enum class Button : std::uint8_t
	{
		Move,
		Skill,

		// One of the Acts each.
		Sprint,
		Close,
		Power,
		Swap,
		Ability,
		Pause,
		Song,
		Shoot,
		Pass,
		Lob,
		Through,
		Chip,
		Driven,
		Tackle,
		Slide,
		Hit,
		Switch,
		Rush,

		// The menus'.
		Confirm,
		Back,
		PageLeft,
		PageRight,
		Extra,
		More,
		Count
	};

	class StrikersInput
	{

	  public:

		StrikersInput() { spent.fill(true); }

		// Once per frame, before anything reads it. live: somebody plays now. What is pressed while
		// not (in a menu, on the pause screen, to skip a replay) does nothing in play until it has
		// been let go.
		void Poll(const Engine::Scene& scene, float realDt, bool live = false);

		const PlayerInput& Play() const { return play; }

		// Fresh presses; the directions repeat.
		bool Pressed(Pad pad) const { return presses.WasPressed(static_cast<std::size_t>(pad)); }

		bool Held(Pad pad) const { return presses.IsDown(static_cast<std::size_t>(pad)); }

		bool AnyPressed() const { return any; }

		// On with it: the confirm button, or a click where there is nothing to click on.
		bool Skips() const { return Pressed(Pad::Confirm) || clicked; }

		// Has the mouse been moved just now? What comes to lie under a still pointer is not pointed at.
		bool PointerMoved() const { return moved > 0.0f; }

		// All that is held now does nothing in play until it has been let go.
		void Spend() { spent.fill(true); }

		// Which of the two was touched last: the prompts follow it, from scene to scene.
		static bool UsingGamepad() { return gamepad; }

		// Is anything at all held down?
		static bool AnythingDown(const Engine::Scene& scene);

		// The key, button or notch that is down now, for choosing one; nothing if none is.
		static Press DownNow(const Engine::Scene& scene, bool onPad);

	  private:

		PlayerInput play;
		Swim::Input::PressRepeat<static_cast<std::size_t>(Pad::Count), static_cast<std::size_t>(Pad::Right) + 1> presses;
		std::array<bool, ActCount> spent{}; // Held since before it counted.
		std::array<float, 2> notch{};		// A notch of the wheel, up and down, lasts a few ticks.
		float moved = 0.0f;
		static inline bool gamepad = false;
		bool any = false;
		bool clicked = false;
		bool primed = false;

	};

	// The key or button of a prompt. Of a hand on the mouse and one on the keys alone, the one that
	// was used last. Nothing for the sticks, for Move and Skill on the keys, and where none is set.
	Press PromptPress(Button button, bool gamepad);

	// "A", "RT", "LMB": what is written on it.
	std::string ButtonLabel(Button button, bool gamepad);

	// Another number whenever a prompt on screen may have to look different.
	int PromptStamp();

} // namespace SuperStrikers
