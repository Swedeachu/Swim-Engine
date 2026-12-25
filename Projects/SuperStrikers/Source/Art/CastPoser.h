#pragma once

#include "Art/CastBody.h"
#include "Art/CastPoses.h"
#include "Art/CastTumble.h"

// Turns what the match says about a player (PlayerView, BallView) into their skeleton, every frame.
// The key poses are played in step with the action; the feet are put down where the ground is and
// stay there; the foot, head or hands go to the ball itself at the contact; and whatever changes is
// blended from where the body was, with the speed it had.
namespace SuperStrikers::Art
{

	// What of the foot meets the ball.
	enum class Boot : std::uint8_t
	{
		Laces,
		Inside,
		Heel,
		Sole,
	};

	class Poser
	{

	  public:

		struct Frame
		{
			PlayerView Player;
			BallView Ball;
			bool Owns = false;	 // The ball is this player's.
			bool Show = false;	 // Alone, for a menu: looks at the camera, fidgets at once.
			glm::vec3 Watch{ 0.0f }; // World: what to look at when there is no ball (Show).
			float Scale = 1.0f;
			float Dt = 0.0f;
			bool Cut = false;	 // Nothing before this counts.
		};

		// `skeleton` must outlive it.
		void Begin(const Skeleton& skeleton, const Manner& manner, int team, bool captain, std::uint32_t seed);

		void Update(const Frame& frame);

		const Joints& Bones() const { return joints; }

		const glm::mat4& World() const { return world; }

		std::uint64_t Revision() const { return revision; }

		// World.
		glm::vec3 At(Joint joint) const;
		glm::vec3 HeadMiddle() const;
		glm::vec3 Palm(bool right) const;
		// What of the foot strikes the ball: laces, or the inside for passes.
		glm::vec3 Striker(bool right, Boot with) const;
		glm::vec3 Brow() const; // What heads it.

		// The ball is in the hands: its middle.
		bool Holds(glm::vec3& at) const;

		// The foot is on the ground and meant to stay where it is.
		bool Planted(bool right) const { return feet[right ? 1 : 0].Down && stand[right ? 1 : 0] > 0.98f; }

		glm::vec3 Sole(bool right) const { return At(right ? ToeR : ToeL); }

	  private:

		struct FootState
		{
			glm::vec2 At{ 0.0f };	// World: the ball of the foot.
			glm::vec2 From{ 0.0f }; // Where a step began.
			float Height = 0.0f;	// Model metres.
			float Heel = 0.0f;		// Degrees the heel is up (negative: the toes).
			float FromHeel = 0.0f;
			float Toes = 0.0f;		// Degrees they bend.
			float FromHeight = 0.0f;
			float Way = 0.0f;		// Heading.
			float FromWay = 0.0f;
			float Step = 1.0f;		// 0..1 through a step.
			float Seconds = 0.2f;	// A timed one's length.
			bool Timed = false;
			bool Down = true;
			float Stood = 1.0f; // Seconds since it came down.
			bool Strained = false; // The leg does not reach it any more.
		};

		const Clip* Choose(const Frame& frame, bool& ownLegs);
		float Beat(const Frame& frame, const Clip& clip);
		Figure Running(const Frame& frame, float speed, const glm::vec2& way);
		void Walk(const Frame& frame, const Clip* clip, float speed, const glm::vec2& way, const std::array<glm::vec2, 2>& homes, const std::array<float, 2>& stands);
		void Gaze(const Frame& frame, float weight);
		void StartBlend(float seconds);
		void ApplyBlend(float dt);
		glm::vec3 Local(const glm::vec3& worldPoint) const { return glm::vec3(inverse * glm::vec4(worldPoint, 1.0f)); }

		const Skeleton* skeleton = nullptr;
		Manner manner;
		int team = 0;
		bool captain = false;
		float seed = 0.0f; // 0..1: nobody blinks together.

		Pose pose;
		Joints joints{};
		glm::mat4 world{ 1.0f };
		glm::mat4 inverse{ 1.0f };
		std::uint64_t revision = 0;
		bool ready = false;

		// What it did last.
		Action doing = Action::Count;
		std::uint8_t variant = 0;
		float actionTime = 0.0f;
		float since = 0.0f; // Seconds in this action, by its own clock.
		float beat = 0.0f;
		float grounded = -1.0f; // Seconds since a fall reached the ground.
		bool fellFront = false;
		bool goesDown = false; // On the way to the ground, before what is done there.
		float fallYaw = 0.0f; // Degrees the fall lies off the heading.
		int trap = 0;
		Pose free; // The pose before the feet and hands went where they must.
		std::array<glm::quat, CoreJoints> lastTurn{};
		glm::vec3 lastHips{ 0.0f };
		float lastHeading = 0.0f;

		// What is left of what was before.
		std::array<glm::vec3, CoreJoints> offset{};
		std::array<glm::vec3, CoreJoints> offsetSpeed{};
		std::array<glm::vec3, CoreJoints> turnSpeed{};
		glm::vec3 hipOffset{ 0.0f };
		glm::vec3 hipOffsetSpeed{ 0.0f };
		glm::vec3 hipSpeed{ 0.0f };
		std::array<float, CoreJoints> ease{};
		float hipEase = 40.0f;

		std::array<FootState, 2> feet{};
		std::array<float, 2> stand{ 1.0f, 1.0f };
		float phase = 0.0f; // Of the stride: 0 the right foot lands, 0.5 the left.
		float debt = 0.0f;	// Of phase still to be made up.
		float sway = 0.0f;	// The same for the body over the feet.
		bool going = false;
		float walkHeading = 0.0f;
		glm::vec2 lean{ 0.0f };			 // Degrees: pitch, roll.
		glm::vec2 bearing{ 0.0f, 1.0f }; // Which way the body thinks it goes: right, forward.
		float duty = 0.6f;
		float drop = 0.0f; // Of the hips, so both feet reach.

		glm::vec2 lastVelocity{ 0.0f };
		glm::vec2 push{ 0.0f }; // Acceleration, smoothed.
		float touched = 10.0f;	// Seconds since a foot was on the ball at the feet.
		float lastTouchAge = 10.0f;
		Boot touchWith = Boot::Laces;
		float wobble = 0.0f;
		float dribble = 0.0f;
		glm::vec3 carry{ 0.0f };  // The body taken to the ball, model metres.
		glm::vec3 target{ 0.0f }; // World: where the ball was met.
		bool met = false;
		float bodyTilt = 0.0f;	// How far the ground lifted the hips.
		float bodyYaw = 0.0f;	// Radians the hips look off the heading, to the right.

		float grasp = 0.0f;	  // The hands at the ball, 0..1; and where, from the chest.
		std::array<glm::vec3, 2> hands{};
		float kicking = 0.0f; // The boot at it; and where, from the hips.
		bool struck = true;
		glm::vec3 boot{ 0.0f };

		glm::vec2 gaze{ 0.0f }; // Yaw left, pitch down; degrees.
		glm::vec2 eyes{ 0.0f };
		float time = 0.0f;
		float quiet = 0.0f; // Seconds standing about.
		float habit = -1.0f;
		int habits = 0;
		bool holding = false;
		glm::vec3 held{ 0.0f };
		Swinging swinging;
		Tumble tumble; // What knocks and falls do to it.
		float lastBlowAge = 10.0f;
		glm::vec3 lastPlace{ 0.0f };
		std::array<float, 2> loose{}; // How far past the usual a leg may go: it kicks, or just did.

	};

	// Seconds of an action where the foot, head or hands should be at the ball, on these clips.
	bool MeetsBall(Action action);

} // namespace SuperStrikers::Art
