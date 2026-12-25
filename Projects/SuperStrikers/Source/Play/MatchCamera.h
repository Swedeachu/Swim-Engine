#pragma once

#include "Play/MatchReel.h"
#include "Sim/Rules.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

// Who looks from where. Numbers only: the scene hands the result to the engine's camera, and a
// test can follow a whole match with it.
namespace SuperStrikers
{

	struct View
	{
		glm::vec3 Eye{ 0.0f, 14.0f, 24.0f };
		glm::vec3 Target{ 0.0f };
		float Fov = 34.0f; // Upright, degrees.
	};

	View Mix(const View& a, const View& b, float t);

	using Heads = std::array<glm::vec3, MaxPlayers>;

	// The live picture: the broadcast camera, and the closer ones whenever the ball is dead.
	class MatchCamera
	{

	  public:

		// `clamp`: keeps a place clear of the stands. May be empty.
		void Start(const Pitch& pitch, std::function<glm::vec3(const glm::vec3&)> clamp, std::uint32_t seed);

		void OnEvent(const MatchEvent& event, const MatchSnapshot& view);

		// realDt: the viewer's seconds, whatever the match's pace. person: the side played, or -1.
		void Update(const MatchSnapshot& view, const Heads& heads, const Tuning& tuning, float realDt, int person);

		const View& Get() const { return shown; }

		// True once after the shot changed without a move between.
		bool TakeCut();

		bool Wide() const { return shot == Shot::Broadcast || shot == Shot::Flight; } // The view play is followed in.

		// From here on as if it had always looked there (after a replay, on another channel).
		void Jump() { fresh = true; }

		void Shake(float amount) { trauma = std::min(1.0f, trauma + amount); }

		// The ground itself: up and down (-1..1) this frame, and how much of any shaking is wanted (0..1).
		void Rock(float height, float share)
		{
			rock = height;
			steady = share;
		}

		// The stick, as the player sees the pitch, to the pitch: from behind a penalty "right" is across.
		glm::vec2 ToPitch(const glm::vec2& stick) const;

		// A close shot of somebody: the HUD keeps out of its way.
		bool Close() const { return shot == Shot::Close || shot == Shot::Scorer || shot == Shot::WalkOn || shot == Shot::Crane; }

		float Trauma() const { return trauma; }

	  private:

		enum class Shot : std::uint8_t
		{
			Broadcast,
			WalkOn,
			Close,	// Of one player.
			Behind, // A penalty, a free kick near the goal.
			Super,
			Flight, // After a super strike.
			Scorer,
			Crane,	// Breaks and the end.
		};

		void To(Shot next, float blend); // blend 0: a cut.

		View Broadcast(const MatchSnapshot& view, const Tuning& tuning, float dt);

		View CloseUp(const MatchSnapshot& view, const Heads& heads, int player, float dt);

		glm::vec3 Clear(const glm::vec3& eye) const;

		float Next(); // 0..1.

		Pitch field;
		std::function<glm::vec3(const glm::vec3&)> clamp;
		Shot shot = Shot::Broadcast;
		int part = 0; // Of a shot that has several.
		bool cutBack = false; // From this close-up there is no move back, but a cut.
		float shotTime = 0.0f;
		float clock = 0.0f;
		int who = -1;
		float closeLeft = 0.0f;
		float side = 1.0f;
		glm::vec2 focus{ 0.0f };
		glm::vec2 focusSpeed{ 0.0f };
		float near = 0.0f; // 0..1, towards a goal.
		float push = 0.0f; // Closer for a moment.
		glm::vec3 follow{ 0.0f };
		float closeTurn = 0.0f; // Where a close-up stands round its player.
		glm::vec3 flightWay{ 1.0f, 0.0f, 0.0f };
		View now;
		View from;
		View shown;
		float blendTime = 0.0f;
		float blendLength = 0.0f;
		bool cut = true;
		bool fresh = true;
		float trauma = 0.0f;
		float rock = 0.0f;
		float steady = 1.0f;
		std::uint32_t dice = 1;

	};

	// What made a goal, for its replay.
	struct Highlight
	{
		std::uint32_t Kick = 0; // The tick of the strike,
		std::uint32_t Goal = 0; // and of the ball over the line.
		int Scorer = -1;
		int Team = 0; // The side it counts for.
		bool Super = false;
		glm::vec3 From{ 0.0f }; // Where it was struck.
		int Fouled = -1;		// Not a goal but a foul, on this one: Kick is when it happened.
		bool Hard = false;		// Worth a second look.
	};

	// A replay: which ticks, how fast, from where. Two angles of the same goal, the second slowed
	// down round the strike.
	class ReplayDirector
	{

	  public:

		void Begin(const MatchReel& reel, const Highlight& highlight, const Pitch& pitch, std::function<glm::vec3(const glm::vec3&)> clamp, std::uint32_t seed);

		// Only the last few seconds, as they were (the pause screen's own).
		void BeginLast(const MatchReel& reel, const Pitch& pitch, std::function<glm::vec3(const glm::vec3&)> clamp, float seconds);

		bool Playing() const { return angle < static_cast<int>(angles.size()); }

		// Once a frame; view is what At(Tick()) shows.
		void Update(const MatchSnapshot& view, float realDt);

		double Tick() const { return tick; }

		// Seconds until it is over, about.
		float Left() const;

		// 0 as it was .. 1 all but standing.
		float Slow() const { return slow; }

		const View& Get() const { return shown; }

		bool TakeCut();

		void Stop() { angles.clear(); angle = 0; }

	  private:

		enum class Kind : std::uint8_t
		{
			Touchline, // Low, on the near side, along with the ball.
			Goal,	   // From behind the net.
			Post,	   // Beside the goal, low, along the line.
			Striker,   // Behind whoever struck it.
			High,	   // Over the goal, down the pitch.
			Far,	   // The other side's stand.
			Foul,	   // Low and near, on the two of them.
			FoulBack,  // The same from the other side.
		};

		struct Angle
		{
			Kind From = Kind::Touchline;
			double Start = 0.0;
			double End = 0.0;
			double Dwell = 0.0; // Slowest here; 0 never.
			float Slowest = 1.0f;
		};

		View Look(const Angle& angle, const MatchSnapshot& view, float dt, bool first);

		std::vector<Angle> angles;
		int angle = 0;
		double tick = 0.0;
		float slow = 0.0f;
		Highlight what;
		Pitch field;
		std::function<glm::vec3(const glm::vec3&)> clamp;
		glm::vec3 look{ 0.0f };
		View shown;
		bool cut = false;
		bool begun = false;

	};

} // namespace SuperStrikers
