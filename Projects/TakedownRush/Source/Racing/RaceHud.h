#pragma once

#include "Racing/BoostMeter.h"
#include "Racing/RaceDirector.h"
#include "Racing/RaceUi.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	class UiLibrary;
} // namespace Engine

// The race HUD, in the loud style of the PS2-era arcade racers: place and lap in the top
// left, the speedo and a long boost bar in the bottom right, the minimap, big slammed-in
// callouts for every takedown, near miss and big air, the countdown, name tags over the
// rivals (RIVAL over whoever last took you out), the song playing, and the results.
// How all of it looks is in the project's Assets/Ui.
namespace TakedownRush
{

	class RaceHud
	{

	  public:

		void Build(Engine::Scene& scene, const RaceDirector& race);

		void Destroy(Engine::Scene& scene);

		void Update(Engine::Scene& scene, const RaceDirector& race, float realDt, bool cinematic, const std::string& nowPlaying);

		// Nothing of it is seen while the pause screen is up.
		void Cover(bool value);

		void OnEvent(const RaceEvent& event, const RaceDirector& race);

		// Shows the controls for a while (and again on request).
		void ShowControls(float seconds) { controlsFor = seconds; }

		bool ResultsShown() const { return resultsShown; }

		// Something found or smashed: a line in the middle, and the count for the results.
		void Found(const std::string& text, const std::string& sub, bool first);

		// A Grand Prix's points in place of the race's results.
		void ShowCup(Engine::Scene& scene);

		bool CupShown() const { return cupShown; }

		// The race has been over for a moment: ShowResults next.
		bool ResultsDue() const { return !resultsShown && resultsWait > 2.5f; }

		void ShowResults(Engine::Scene& scene, const RaceDirector& race);

		// Makes a callout as big as it has to be, banner and all. 80: as the prefab has it.
		static void ScaleCallout(Engine::UiParts& parts, float size);

	  private:

		// size: 80 is as large as the prefab has it.
		void Callout(const std::string& text, const std::string& sub, std::uint32_t color, float size = 64.0f);

		void Count(const std::string& text);

		void BuildMinimap(const RaceDirector& race);

		void MoveMarkers(Engine::Scene& scene, const RaceDirector& race, bool cinematic);

		// The rows, again and again: a rival comes home, or its estimate moves.
		void FillResults(const RaceDirector& race);

		std::unique_ptr<Engine::UiPage> page; // Assets/Ui/RaceHud.swimprefab, and the others beside it.
		std::unique_ptr<Engine::UiPage> song;
		std::unique_ptr<Engine::UiPage> breaker;
		std::unique_ptr<Engine::UiPage> results;
		std::unique_ptr<Engine::UiPage> standings; // Of the Grand Prix.
		Engine::UiLibrary* library = nullptr;
		glm::vec2 inset{ 0.0f }; // The picture's own black bars, fractions of the window per side.
		float gauges = 1.0f;	 // How much of them is seen.
		BoostMeter boostMeter;
		std::string songShown; // The title the banner last announced.
		float songFor = 0.0f;  // Seconds the banner stays out.
		bool songOut = false;
		bool covered = false;
		MapFrame map;
		std::vector<Swim::UI::UiNodeId> mapDots;

		struct Shout
		{
			std::unique_ptr<Engine::UiView> View;
			float Age = 0.0f;
		};

		std::vector<Shout> shouts;
		float countdownAge = 10.0f;
		float controlsFor = 0.0f;
		bool resultsShown = false;
		bool cupShown = false;
		int foundNow = 0; // New this race.
		float resultsRefresh = 0.0f;
		float resultsWait = 0.0f;
	};

} // namespace TakedownRush
