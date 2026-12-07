#pragma once

#include "Game/Racing/RaceDirector.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>

namespace Engine
{
	class Scene;
} // namespace Engine

// The race's cameras: the intro sweep over the grid, the chase camera (near, far, bumper,
// with free look and a look-back), and the cinematics the game cuts to: the crash camera
// circling the player's wreck, the takedown camera tracking the victim in slow motion while
// the player's car drives itself, and the finish orbit. It also drives the screen effects
// (zoom blur on boost, letterbox, flash, shake) and the time scale.
namespace Game::Racing
{

	struct CameraInput
	{
		glm::vec2 Look{ 0.0f }; // -1..1: right stick or mouse, orbit around the car.
		bool LookBack = false;
		bool CycleView = false;
		glm::vec2 Drag{ 0.0f }; // Pixels dragged with the right mouse button this frame.
	};

	class RaceCamera
	{

	  public:

		enum class Shot : std::uint8_t
		{
			Intro,
			Chase,
			Crash,
			Takedown,
			Finish,
		};

		void Reset(Engine::Scene& scene, RaceDirector& race);

		// `realDt`: wall-clock seconds (the camera keeps its pace in slow motion).
		void Update(Engine::Scene& scene, RaceDirector& race, float realDt, const CameraInput& input, float shake);

		void OnEvent(Engine::Scene& scene, const RaceEvent& event, RaceDirector& race);

		// Back to normal (leaving the scene).
		void Release(Engine::Scene& scene);

		Shot GetShot() const { return shot; }

		bool IntroDone() const { return shot != Shot::Intro; }

		// 0..1: how deep the slow motion is now.
		float SlowMotion() const { return slow; }

		// 0..1: how enclosed the camera is (tunnels, covered alleys).
		float Enclosure() const { return enclosure; }

		glm::vec3 Position() const { return eye; }

		// The screen's right, flat on the ground.
		glm::vec3 ScreenRight() const
		{
			const glm::vec3 f = target - eye;
			const glm::vec3 r(-f.z, 0.0f, f.x);
			return glm::length(r) > 1e-3f ? glm::normalize(r) : glm::vec3(1.0f, 0.0f, 0.0f);
		}

		int View() const { return view; }

		// 0 far chase, 1 near chase, 2 bumper.
		static constexpr int ViewCount = 3;

	  private:

		void SetTimeScale(Engine::Scene& scene, float scale);

		// Changes shot. Blends from where the camera is over ~0.6 s unless snap (the intro).
		void Cut(Shot next, float duration, int subject, bool snap = false);

		Shot shot = Shot::Intro;
		float shotTime = 0.0f;
		float shotLength = 0.0f;
		int subject = -1;
		int view = 0;
		glm::vec3 eye{ 0.0f };
		glm::vec3 target{ 0.0f };
		glm::vec3 smoothForward{ 0.0f, 0.0f, -1.0f };
		glm::vec2 look{ 0.0f };
		float fov = 70.0f;
		float slow = 0.0f;
		float timeScale = 1.0f;
		float enclosure = 0.0f;
		float flash = 0.0f;
		float letterbox = 0.0f;
		float kick = 0.0f; // Shake from hits.
		float orbit = 0.0f;
		float crashPitch = 0.34f; // Crash camera: radians above the wreck.
		bool crashSteered = false; // The player has turned the crash camera (no more auto-circling).
		bool cut = true;
		float lastTakedownCam = -100.0f;
		float clock = 0.0f;		 // Wall-clock seconds (bob and shake keep pace in slow motion).
		float speedFeel = 0.0f;	 // 0..1 smoothed speed for the screen effects.
		float boostFeel = 0.0f;	 // 0..1 smoothed boost.
		float boostPunch = 0.0f; // FOV punch when a boost starts.
		bool wasBoosting = false;
		glm::vec3 shownEye{ 0.0f };	 // What the camera actually showed last frame (blend start).
		glm::vec3 shownTarget{ 0.0f };
		float shownFov = 70.0f;
		glm::vec3 blendEye{ 0.0f };
		glm::vec3 blendTarget{ 0.0f };
		float blendFov = 70.0f;
		float blendTime = 1.0f;
		float blendLength = 0.0f;
		glm::vec3 lag{ 0.0f }; // Chase cam: how far the eye trails its rigid spot (world, metres).
		float lean = 0.0f;	  // Chase cam: smoothed sideways look into turns and drifts.
	};

} // namespace Game::Racing
