#pragma once

#include "Game/ThemedPause.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/GameGraphics.h"
#include "Game/Racing/RaceAudio.h"
#include "Game/Racing/RaceCamera.h"
#include "Game/Racing/RaceDirector.h"
#include "Game/Racing/RaceFx.h"
#include "Game/Racing/WreckFires.h"
#include "Game/Racing/RaceDrivers.h"
#include "Game/Racing/RaceHud.h"
#include "Game/Racing/RaceInput.h"
#include "Game/Racing/RaceLook.h"
#include "Game/Racing/Smash.h"
#include "Game/Racing/PreparedTrack.h"
#include "Game/Racing/Showreel.h"

#include <memory>

namespace Game
{

	// Takedown Rush: one event (Race, Road Rage or Eliminator) on one of the ten tracks, as the
	// racing menu set it up in Racing::CurrentSession(). Ends on the results, then the podium.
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

		Stage stage = Stage::Course;
		Racing::Showreel reel;
		float loadTime = 0.0f;
		float leastTime = 0.0f;
		int settle = 0;
		int shownFor = 0; // Frames of the loading picture so far.
		int arriving = 0; // Frames of the race until it may be seen.

		void HandleEvent(const Racing::RaceEvent& event);

		// Tyre smoke, boost flames and road spray of the cars near the camera.
		void CarEffects(float dt);

		// racing_log: the run's story on stdout (test runs).
		void LogEvent(const Racing::RaceEvent& event);

		void LogStatus(float realDt);

		// The shows at the stunt jumps, timed to the player.
		void PlayStunts(float dt);

		void BurnThings();

		void LogResults();

		Graphics::Look look{ Graphics::Game::Racing };
		ThemedPause pause;
		void BuildPause(const std::string& title);
		std::unique_ptr<Racing::Course> course;
		Racing::RaceLook raceLook;
		Racing::RaceDirector race;
		Racing::RaceCamera camera;
		Racing::RaceHud hud;
		Racing::RaceAudio audio;
		Racing::RaceFx fx;
		Racing::WreckFires wreckFires;
		float sparkSide = 1.0f; // Shunt showers fly off alternate sides.
		Racing::RaceDrivers drivers;
		Racing::Smash smash;
		void SmashThings(float dt);
		std::vector<Racing::TargetHit> targetHits; // Since the last frame.
		bool jumpLanded = false;
		int smashRun = 0; // Things gone through one after another.
		float smashedAt = -1e9f;
		Racing::RaceInput input;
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

} // namespace Game
