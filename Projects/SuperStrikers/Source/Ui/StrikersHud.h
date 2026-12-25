#pragma once

#include "Engine/Systems/UI/UiDocument.h"
#include "Sim/Match.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// What lies over a match: the score with its clock, cards and hype, the power-ups and the captain's
// move, who has the ball and who would get it, the shot being charged, the super strike's two
// stops, what just happened in big letters, prompts until they are known by heart, and the
// broadcast's own graphics (replays between bars, the other channels' scores, lower thirds).
// Everything comes from a snapshot, so a replay and another channel look the same.
namespace SuperStrikers
{

	// Another match being played at the same time.
	struct ChannelScore
	{
		int Home = 0; // Teams.
		int Away = 1;
		int HomeGoals = 0;
		int AwayGoals = 0;
		float Minute = 0.0f; // As a scoreboard shows it.
		bool Over = false;
		bool Current = false; // The one on screen.
	};

	// Training: what takes the place of the score and the clock.
	struct ArenaScore
	{
		bool On = false;
		int Drill = 0; // ArenaDrill.
		int Attempts = 0;
		int Goals = 0;
		int Streak = 0;
		int Best = 0;
		std::string Verdict;		 // Of the last attempt: "GOAL", "SAVED", "WIDE".
		float VerdictAge = 1000.0f; // Seconds since it fell.
	};

	struct HudState
	{
		bool Replay = false; // A goal or a foul again, between bars.
		int Culprit = -1; // A foul: whose, on whom and what it brought.
		int Victim = -1;
		CardColor Card = CardColor::None;
		bool Gamepad = false;
		bool Paused = false;
		bool Near = false; // The camera is down among the players: no radar over their feet.
		bool Watching = false; // A broadcast: nobody plays this one.
		std::string Channel;   // "PIER NINE  -  QUARTER-FINALS"; may be empty.
		std::vector<ChannelScore> Others;
		std::string Song;		// Playing now.
		float SongAge = 1000.0f; // Seconds since it began.
		glm::mat4 ViewProjection{ 1.0f };
		glm::vec2 Size{ 1920.0f, 1080.0f }; // Of the picture, pixels.
		std::array<glm::vec3, MaxPlayers> Heads{}; // The top of each player's head.
		ArenaScore Arena;
	};

	class StrikersHud
	{

	  public:

		StrikersHud();

		~StrikersHud();

		StrikersHud(const StrikersHud&) = delete;
		StrikersHud& operator=(const StrikersHud&) = delete;

		void Build(Engine::Scene& scene, const Match& match);

		// Once a frame. `shown`: the moment on screen (a replay's differs from the match's own).
		void Update(Engine::Scene& scene, const Match& match, const MatchSnapshot& shown, const HudState& state, float realDt);

		// Every event of the match as it is played (not the ones a replay plays again).
		void OnEvent(const MatchEvent& event, const Match& match);

		// A wipe over the whole picture in the sides' colours. `covered` is called when nothing can be
		// seen of what is behind it, for whatever would be an ugly jump.
		static constexpr float WipeSeconds = 0.34f;
		void Wipe(std::function<void()> covered);

		bool Wiping() const;

		void Destroy(Engine::Scene& scene);

	  private:

		struct Parts;

		std::unique_ptr<Parts> parts;

	};

} // namespace SuperStrikers
