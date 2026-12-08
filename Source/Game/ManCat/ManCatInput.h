#pragma once

#include <glm/glm.hpp>

#include <array>

namespace Engine
{
	class Scene;
} // namespace Engine

// Man Cat's controls, keyboard and mouse or any SDL gamepad, read into one struct (the
// autopilot fills the same struct).
//
//                    Keyboard / mouse          Gamepad
//   Move             W A S D                   left stick
//   Camera           mouse                     right stick
//   Run              hold Space                hold A
//   Jump / glide     tap Space / Space in air  tap A / A in air
//   Grapnel boost    hold F / double-tap Space hold RB / double-tap A (while grappling)
//   Hurdle / slam    double-tap Space at a thug double-tap A at a thug (over him; off a stunned one)
//   Evade            double-tap Space (fight)  double-tap A (fight)
//   Slide / dive     Shift                     B (running / in the air)
//   Glide pitch      W dive, S pull up         left stick forward / back (gliding)
//   Grapple          F                         RB
//   Strike           left mouse                X
//   Critical strike  left mouse (in rhythm)    X (in rhythm)
//   Counter / parry  right mouse or V          Y   (then strike in the window: the riposte)
//   Cape stun        middle mouse, X, Shift    B (in a fight); three quickly: ultra stun
//   Beatdown         mash strike on a stunned  mash X on a stunned thug
//   Gadgets          1 2 3 4 5 (aim, fire LMB) d-pad / LT aim, RT fire
//   Pick a gadget    mouse wheel               d-pad
//   Quickfire        double-tap 1 to 5         tap RT
//   Specials         E Q R T                   LB + X / Y / A / B
//   Cat Vision       C                         left stick click
//   Pause            Escape                    Start
namespace Game::ManCat
{

	struct Controls
	{
		glm::vec2 Move{ 0.0f };	 // x right, y forward, length <= 1.
		glm::vec2 Look{ 0.0f };	 // Radians this frame (yaw right, pitch up).
		bool Run = false;		 // Held.
		bool Jump = false;		 // Tapped (released quickly).
		bool JumpHeld = false;	 // Glide while airborne.
		bool DoubleJump = false; // Double tap: boost / evade.
		bool Slide = false;		 // Pressed.
		bool Dive = false;		 // Held.
		bool Grapple = false;
		bool GrappleHeld = false; // Held through the pull: the boost.
		bool Strike = false;
		bool Crit = false;
		bool Counter = false;
		bool Stun = false;
		int Gadget = 0;		 // 1..5 pressed (aim with it).
		int QuickGadget = 0; // 1..5 quickfire.
		int Cycle = 0;		 // Mouse wheel: -1 the gadget before, +1 the one after.
		bool AimHeld = false;
		bool Fire = false;
		bool CancelAim = false;
		int Special = 0; // 1 E, 2 Q, 3 R, 4 T.
		bool CatVision = false;
		bool Help = false;
		bool Gamepad = false;
		bool PitchStick = false; // The glide's pitch from Move.y (a gamepad, the autopilot), not from the camera.
		bool Any = false;
	};

	class ControlReader
	{

	  public:

		// realDt: unscaled seconds (double taps stay the same in slow motion).
		Controls Read(const Engine::Scene& scene, float realDt, bool fighting, bool airborne, bool sprinting);

		void SetSensitivity(float value) { sensitivity = value; }

		void SetInvertY(bool value) { invertY = value; }

	  private:

		float time = 0.0f;
		float spaceDown = -1.0f;	   // When Space / A went down.
		float lastSpaceTap = -10.0f; // For double taps.
		std::array<float, 6> lastGadget{ -10.0f, -10.0f, -10.0f, -10.0f, -10.0f, -10.0f };
		int padGadget = 1;
		float lastRight = 0.0f;
		bool wasPad = false;
		std::array<bool, 32> was{};
		float sensitivity = 1.0f;
		bool invertY = false;

	};

} // namespace Game::ManCat
