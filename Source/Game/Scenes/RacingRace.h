#pragma once

#include "Game/ThemedPause.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"
#include "Game/Racing/RaceAudio.h"
#include "Game/Racing/RaceCamera.h"
#include "Game/Racing/RaceDirector.h"
#include "Game/Racing/RaceFx.h"
#include "Game/Racing/RaceDrivers.h"
#include "Game/Racing/RaceHud.h"
#include "Game/Racing/RaceInput.h"
#include "Game/Racing/RaceLook.h"
#include "Game/Racing/Track.h"
#include "Game/Racing/TrackScenery.h"

#include <memory>

namespace Game
{

	// Takedown Rush: one event (Race, Road Rage or Eliminator) on one of the ten tracks, as the
	// racing menu set it up in Racing::CurrentSession(). Ends on the results, then the podium.
	class RacingRace : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		void FixedUpdate(unsigned int tickThisSecond) override;

		int Exit() override;

	  private:

		void HandleEvent(const Racing::RaceEvent& event);

		// Tyre smoke, boost flames and road spray of the cars near the camera.
		void CarEffects(float dt);

		// racing_log: the run's story on stdout (test runs).
		void LogEvent(const Racing::RaceEvent& event);

		void LogStatus(float realDt);

		void LogResults();

		Engine::SceneLook look;
		ThemedPause pause;
		void BuildPause(const std::string& title);
		std::unique_ptr<Racing::Track> track;
		Racing::TrackScenery scenery;
		Racing::RaceLook raceLook;
		Racing::RaceDirector race;
		Racing::RaceCamera camera;
		Racing::RaceHud hud;
		Racing::RaceAudio audio;
		Racing::RaceFx fx;
		float sparkSide = 1.0f; // Shunt showers fly off alternate sides.
		Racing::RaceDrivers drivers;
		Racing::RaceInput input;
		float resultsFor = 0.0f;
		bool breakerTested = false;	  // racing_breaker_test has wrecked the player this race.
		glm::vec3 wreckRight{ 0.0f }; // Crash breaker: the camera's right, for steering the wreck.
		// Test-run numbers.
		struct RunStats
		{
			int Frames = 0;
			double FrameSeconds = 0.0;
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
		bool leaving = false;
		bool started = false;
	};

} // namespace Game
