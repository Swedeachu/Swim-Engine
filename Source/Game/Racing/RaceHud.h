#pragma once

#include "Engine/Systems/UI/UiDocument.h"
#include "Game/Racing/BoostMeter.h"
#include "Game/Racing/RaceDirector.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// The race HUD, in the loud style of the PS2-era arcade racers: place and lap in the top
// left, the speedo and a long boost bar in the bottom right, the minimap, big slammed-in
// callouts for every takedown, near miss and big air, the countdown, name tags over the
// rivals (RIVAL over whoever last took you out), the song playing, and the results.
namespace Game::Racing
{

	class RaceHud
	{

	  public:

		void Build(Engine::Scene& scene, const RaceDirector& race);

		void Destroy(Engine::Scene& scene);

		void Update(Engine::Scene& scene, const RaceDirector& race, float realDt, bool cinematic, const std::string& nowPlaying, float sinceSong);

		void OnEvent(const RaceEvent& event, const RaceDirector& race);

		// Shows the controls for a while (and again on request).
		void ShowControls(float seconds) { controlsFor = seconds; }

		bool ResultsShown() const { return resultsShown; }

		// Something found or smashed: a line in the middle, and the count for the results.
		void Found(const std::string& text, const std::string& sub, bool first);

		// A Grand Prix's points in place of the race's results.
		void ShowCup();

		bool CupShown() const { return cupShown; }

	  private:

		using Node = Swim::UI::UiNodeId;

		Node Label(Node parent, const std::string& text, float size, std::uint32_t color, bool bold = true, const Swim::UI::UiStyle& base = {});

		// Display face (huge numbers, callouts).
		Node Big(Node parent, const std::string& text, float size, std::uint32_t color, const Swim::UI::UiStyle& base = {});

		void Callout(const std::string& text, const std::string& sub, std::uint32_t color, float size = 64.0f);

		void BuildMinimap(const RaceDirector& race);

		void ApplyGrunge(Node node);

		void ShowResults(const RaceDirector& race);

		// The rows, again whenever a rival comes home (or its estimate moves).
		void FillResults(const RaceDirector& race);

		std::shared_ptr<Swim::UI::UiDocument> document;
		std::shared_ptr<const Swim::Text::FontCollection> fonts;
		std::shared_ptr<const Swim::Text::FontCollection> bold;
		std::shared_ptr<const Swim::Text::FontCollection> display;
		entt::entity canvas = entt::null;
		Node root{};
		glm::vec2 inset{ 0.0f }; // The picture's own black bars, fractions of the window per side.
		Node topLeft{};
		Node placeLabel{};
		Node placeOf{};
		Node lapLabel{};
		Node timeLabel{};
		Node modeLabel{};
		Node lapBig{};
		Node lapOf{};
		Node lapCaption{};
		Node topRight{};
		Node topCenter{};
		Node modeTitle{};
		Node boostPanel{};
		Node boostMult{};
		BoostMeter boostMeter;
		std::vector<Node> grunge; // Panels that get the grunge texture once it is resident.
		std::uint32_t grungeIndex = 0;
		std::uint32_t markerIndex = 0;
		std::uint32_t signIndex = 0;
		std::vector<Node> signs;
		void ApplySign(Node node); // Callout signs waiting for the sign texture.
		std::uint32_t grungeSampler = 0;
		Node damageBar{};
		Node damageFill{};
		Node speedLabel{};
		Node unitLabel{};
		Node gauge{};
		Node callouts{};
		Node countdownLabel{};
		Node songPanel{};
		Node songLabel{};
		std::string songShown; // The title the banner last announced.
		float songFor = 0.0f;  // Seconds the banner stays out.
		Node controls{};
		Node breakerPanel{}; // Crash breaker: the prompt and the fuse.
		Node breakerFuse{};
		Node breakerKeys{};
		bool breakerFiredShown = false;
		Node minimap{};
		Node results{};
		std::vector<Node> mapDots;
		std::vector<Node> tags;
		glm::vec2 mapMin{ 0.0f };
		float mapScale = 1.0f;
		float mapSize = 220.0f;

		struct Shout
		{
			Node Panel{};
			float Age = 0.0f;
		};

		std::vector<Shout> shouts;
		float countdownAge = 10.0f;
		float controlsFor = 0.0f;
		bool resultsShown = false;
		bool cupShown = false;
		int foundNow = 0; // New this race.
		Node resultsBody{};	 // Everything in the box.
		Node resultsTable{}; // Holds the rows' node, which is made again when they change.
		Node resultsRows{};
		std::string resultsKey; // What the table shows.
		float resultsRefresh = 0.0f;
		float resultsWait = 0.0f;
	};

} // namespace Game::Racing
