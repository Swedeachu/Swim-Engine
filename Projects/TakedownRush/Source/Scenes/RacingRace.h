#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Racing/RaceCommands.h"
#include "Racing/CourseProps.h"
#include "Racing/RaceAudio.h"
#include "Racing/RaceRumble.h"
#include "Racing/RaceCamera.h"
#include "Racing/RaceDirector.h"
#include "Racing/RaceFx.h"
#include "Racing/WreckFires.h"
#include "Racing/RaceDrivers.h"
#include "Racing/RaceHud.h"
#include "Racing/RacePause.h"
#include "Racing/RaceInput.h"
#include "Racing/RaceLook.h"
#include "Racing/Smash.h"
#include "Racing/PreparedTrack.h"
#include "Racing/Showreel.h"

#include <memory>

namespace TakedownRush
{

	// Takedown Rush: one event (Race, Road Rage or Eliminator) on one of the ten tracks, as the
	// racing menu set it up in TakedownRush::CurrentSession(). Ends on the results, then the podium.
	// It opens on the reel (a car flat out through traffic) under the loading card. The course is
	// worked out on helper threads and put into this same scene a little every frame, out of the
	// reel's sight, so the picture never stops moving: then the camera cuts to the grid.
	class RacingRace : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		void FixedUpdate(unsigned int tickThisSecond) override;

		int Exit() override;

	  private:

		// The loading screen. One step a frame, so none of them is felt.
		enum class Stage
		{
			Course,	 // Being worked out and handed to the renderer.
			Scenery, // Put into the scene.
			Grid,
			Traffic,
			Effects,
			Settle, // The cars roll and the shadows and probes catch up, unseen.
			Leaving, // The loading picture swipes away.
			Racing,
		};

		void Load(float realDt);

		void Reveal();

		// Another card over the race, with a swipe.
		void Turn(std::function<void()> change);

		Stage stage = Stage::Course;
		TakedownRush::Showreel reel;
		float loadTime = 0.0f;
		float leastTime = 0.0f;
		int settle = 0;
		int shownFor = 0; // Frames of the loading picture so far.
		bool turning = false; // To another card, which is not up yet.
		int arriving = 0; // Frames of the race until it may be seen.

		void HandleEvent(const TakedownRush::RaceEvent& event);

		// Tyre smoke, boost flames and road spray of the cars near the camera.
		void CarEffects(float dt);

		// racing_log: the run's story on stdout (test runs).
		void LogEvent(const TakedownRush::RaceEvent& event);

		void LogStatus(float realDt);

		// The shows at the stunt jumps, timed to the player.
		void PlayStunts(float dt);

		void BurnThings();

		void LogResults();

		Engine::GameGraphics::Look look{ TakedownRush::GraphicsSettings() };
		TakedownRush::RacePause pause;
		void BuildPause(const std::string& title);
		std::unique_ptr<TakedownRush::Course> course;
		TakedownRush::CourseProps props;
		TakedownRush::RaceLook raceLook;
		TakedownRush::RaceDirector race;
		TakedownRush::RaceCamera camera;
		TakedownRush::RaceHud hud;
		TakedownRush::RaceAudio audio;
		TakedownRush::RaceRumble rumble;
		TakedownRush::RaceFx fx;
		TakedownRush::WreckFires wreckFires;
		float sparkSide = 1.0f; // Shunt showers fly off alternate sides.
		TakedownRush::RaceDrivers drivers;
		TakedownRush::Smash smash;
		void SmashThings(float dt);
		std::vector<TakedownRush::TargetHit> targetHits; // Since the last frame.
		bool jumpLanded = false;
		int smashRun = 0; // Things gone through one after another.
		float smashedAt = -1e9f;
		TakedownRush::RaceInput input;
		float resultsFor = 0.0f;
		bool breakerTested = false;	  // racing_breaker_test has wrecked the player this race.
		glm::vec3 wreckRight{ 0.0f }; // Crash breaker: the camera's right, for steering the wreck.
		// Test-run numbers.
		struct RunStats
		{
			int Frames = 0;
			double FrameSeconds = 0.0;
			int PaceFrames = 0; // Since the last pace line (racing_log 3).
			double PaceSeconds = 0.0;
			float WorstFrame = 0.0f;
			int PlayerWrecks = 0;
			int CpuWrecks = 0;
			int Takedowns = 0;
			int TrafficChecks = 0;
			int NearMisses = 0;
			int Respawns = 0;
			int WallWrecks = 0;
			int TrafficWrecks = 0;
			float NextReport = 10.0f;
			bool Logged = false;
		} run;
		int stunt = -1; // The show that is on,
		int filmed = 0;	  // racing_film: pictures taken so far.
		float stuntClock = 0.0f; // and seconds since the player's take-off in it.
		bool leaving = false;
		bool started = false;
	};

} // namespace TakedownRush
