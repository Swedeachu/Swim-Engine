#pragma once

#include "Game/Racing/RaceCamera.h"
#include "Game/Racing/RaceCar.h"

#include <array>
#include <cstdint>

namespace Engine
{
	class Scene;
} // namespace Engine

// Keyboard, mouse and SDL gamepads, read the same way everywhere in the racer.
//
// Driving
//   Accelerate   W / Up        RT, or A held
//   Brake/rev.   S / Down      LT, or B held
//   Steer        A D / Left Right   left stick, d-pad
//   Drift        Shift         X (with steering)
//   Boost        Space         RB, or A while RT is down
//   Look         mouse         right stick
//   Look back    Q             LB, or right-stick click
//   Camera       C             Back / View
//   Next song    Tab           Y
//   Pause        Escape        Start
// Crash breaker (while wrecked): steer the wreck A D / left stick, orbit the camera by dragging
// with the right mouse button or the right stick, B detonates, Y (or R) respawns.
// Menus: arrows / WASD / d-pad / left stick to move, Enter / Space / A to pick,
// Escape / Backspace / B to go back, Q E / LB RB to change pages, Tab / Y next song.
namespace Game::Racing
{

	enum class Pad : std::uint8_t
	{
		Up,
		Down,
		Left,
		Right,
		Confirm,
		Back,
		SongPrev, // LB, Page Up: the song before.
		Skip,	  // RB, LT, Tab, Page Down, Y: the next song (forward through the history first).
		Pause,
		View,
		Detonate, // B (key or pad): set off the crash breaker.
		Respawn,  // Y (key or pad), R: back on the road from a crash.
		Count
	};

	class RaceInput
	{

	  public:

		// Once per frame, before anything reads it.
		void Poll(const Engine::Scene& scene, float realDt);

		DriveInput Drive() const { return drive; }

		CameraInput Camera() const { return camera; }

		// Fresh presses (menu-style, with auto-repeat for the directions).
		bool Pressed(Pad pad) const { return pressed[static_cast<std::size_t>(pad)]; }

		bool UsingGamepad() const { return gamepad; }

		// Anything pressed at all this frame (skips cinematics).
		bool AnyPressed() const { return any; }

	  private:

		DriveInput drive;
		CameraInput camera;
		std::array<bool, static_cast<std::size_t>(Pad::Count)> down{};
		std::array<bool, static_cast<std::size_t>(Pad::Count)> pressed{};
		std::array<float, static_cast<std::size_t>(Pad::Count)> held{};
		bool gamepad = false;
		bool any = false;
		bool wasLookBack = false;
	};

} // namespace Game::Racing
