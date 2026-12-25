#pragma once

#include "Sim/MatchTypes.h"
#include "Sim/Rules.h"

#include <array>
#include <cstdint>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace SuperStrikers
{

	// What a person holds down this tick; the match works out presses and releases itself.
	// With the ball / without it.
	struct PlayerInput
	{
		glm::vec2 Move{ 0.0f };	 // World: x along the pitch, y across it (+ towards the camera). Length 0..1.
		glm::vec2 Skill{ 0.0f }; // The other stick, the same way: skill moves / switch to the player over there.
		bool Sprint = false;
		bool Close = false;	  // Close control and placed shots / jockey.

		// With the ball, or for when it comes.
		bool Pass = false;
		bool Shoot = false;	  // Held to charge.
		bool Lob = false;	  // Lob and cross.
		bool Through = false; // Through ball.
		bool Chip = false;	  // Held with any of these: lifted.
		bool Driven = false;  // Held with them: low and hard. Both with a shot: wound up all the way.
		bool Trick = false;	  // A skill move the way of Move; back without one.

		// Without it.
		bool Tackle = false;
		bool Slide = false;
		bool Hit = false;	  // The big one.
		bool Switch = false;  // To another player. On one button with Pass it is a pass while the ball is ours.

		bool Power = false;	  // The power-up in front.
		bool Swap = false;	  // Brings the other power-up to the front.
		bool Ability = false; // The captain's own move.
		bool Rush = false;	  // The keeper comes out.
	};

	enum class Control : std::uint8_t
	{
		Computer,
		Person,
	};

	struct MatchSetup
	{
		std::array<int, 2> Teams{ 0, 1 };
		std::array<Control, 2> Controls{ Control::Computer, Control::Computer };
		MatchRules Rules;
		Tuning Tune;
		Weather Sky;
		int Stadium = 0;
		std::uint64_t Seed = 1;
		bool Knockout = false; // Must have a winner, whatever the rules say about a tie.
		bool Fast = false;	   // Nobody is watching: no walk-on, short celebrations and breaks.
	};

	struct GoalRecord
	{
		int Team = 0;	  // The side it counts for.
		int Player = -1;  // Index into the snapshot's players.
		int Assist = -1;
		int Worth = 1;
		bool Super = false;
		bool Own = false;
		float Clock = 0.0f;
		float Minute = 0.0f; // As a scoreboard shows it, 0..90 and beyond.
	};

	struct TeamStats
	{
		int Goals = 0;
		int Shots = 0;
		int OnTarget = 0;
		float ExpectedGoals = 0.0f;
		int Passes = 0;
		int PassesDone = 0;
		int Tackles = 0; // Won.
		int BigHits = 0;
		int Fouls = 0;
		int Yellows = 0;
		int Blues = 0;
		int Reds = 0;
		int Corners = 0;
		int Offsides = 0;
		int Saves = 0;
		int Skills = 0;	 // Defenders beaten.
		int PowerUps = 0;
		int SuperStrikes = 0;
		float Possession = 0.0f; // Seconds with the ball.
	};

	struct PlayerStats
	{
		int Goals = 0;
		int Assists = 0;
		int Shots = 0;
		int Passes = 0;
		int PassesDone = 0;
		int Tackles = 0;
		int BigHits = 0;
		int Saves = 0;
		int Skills = 0;
		float Distance = 0.0f; // Metres run.
		float Rating = 6.0f;   // 0..10.
	};

	// A situation in the arena: the captain with the ball, attacking +x, and who else is there.
	struct Drill
	{
		glm::vec2 Start{ 0.0f };
		int Helpers = 0;	// Teammates.
		int Defenders = 0;	// Besides the keeper.
		bool Cross = false; // A teammate on the wing hits it in.
		bool Penalty = false;
	};

	class MatchCore;

	// One match. Step it sixty times a (game) second; draw View(); empty TakeEvents().
	class Match
	{

	  public:

		explicit Match(const MatchSetup& setup);

		~Match();

		Match(Match&&) noexcept;
		Match& operator=(Match&&) noexcept;

		void Step(const std::array<PlayerInput, 2>& inputs = {});

		const MatchSnapshot& View() const;

		// Since the last call.
		std::vector<MatchEvent> TakeEvents();

		const MatchSetup& Setup() const;
		const Pitch& Field() const;

		// Live, any time. A rule that would tear the pitch up (its size, the number of players) waits
		// for the next match.
		void SetTuning(const Tuning& tuning);
		void SetRules(const MatchRules& rules);
		void SetWeather(const Weather& weather);
		void SetControl(int team, Control control);

		// The bench: how the side is to play from now on.
		void SetStyle(int team, const Style& style);
		const Style& GetStyle(int team) const;

		// The celebration, the talk at half time or the fuss about a foul has been seen, its replay too.
		void ContinueFromGoal();

		// Past the walk-on.
		void SkipIntro();

		// On with it, whatever everybody is waiting for: a celebration, a card, a ball on its way out, a taker
		// on the way to it. False when there is nothing to skip.
		bool Skip();

		// Training from now on: this situation, at once; again for the next. No clock, no kick-offs.
		void BeginDrill(const Drill& drill);

		bool Over() const;

		// 0 home, 1 away, -1 a draw. Once over.
		int Winner() const;

		std::array<int, 2> Score() const;
		const TeamStats& Stats(int team) const;
		const PlayerStats& StatsOf(int player) const;
		const std::vector<GoalRecord>& Goals() const;

		// The player of the match so far.
		int Best() const;

		// The scoreboard's minute.
		float Minute() const;

	  private:

		std::unique_ptr<MatchCore> core;

	};

	// "GANTRY", "BOLTLING 7": what the scoreboard calls a player.
	std::string PlayerName(int team, int slot);

	int ShirtNumber(int slot);

	// Plays it to the end, as fast as it goes. `stop`: give up when true (may be null).
	void PlayOut(Match& match, const std::atomic<bool>* stop = nullptr);

} // namespace SuperStrikers
