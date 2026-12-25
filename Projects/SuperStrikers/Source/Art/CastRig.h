#pragma once

#include "Sim/SimMath.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <vector>

// The skeleton everybody in Super Strikers shares, from a barnacle to a yeti: the same joints in
// the same order, at each character's own proportions, and up to 33 more that hang off it (tails,
// ears, tentacles, coats, wings) and swing by themselves.
//
// Model space: feet at the origin, facing -Z, +X the character's right, +Y up, metres.
namespace SuperStrikers::Art
{

	enum Joint : std::uint8_t
	{
		Pelvis,
		Spine,
		Chest,
		Neck,
		Head,
		Jaw,
		Lids, // Both upper eyelids: turns about the line through the eyes.
		EyeL,
		EyeR,
		BrowL,
		BrowR,
		ShoulderL,
		ArmL,
		ForearmL,
		HandL,
		FingersL,
		ThumbL,
		ShoulderR,
		ArmR,
		ForearmR,
		HandR,
		FingersR,
		ThumbR,
		ThighL,
		ShinL,
		FootL,
		ToeL,
		ThighR,
		ShinR,
		FootR,
		ToeR,
		CoreJoints
	};

	inline constexpr int ExtraJoints = 33;
	inline constexpr int MostJoints = CoreJoints + ExtraJoints;

	const std::array<int, CoreJoints>& Parents();

	// The same joint on the other side (itself in the middle).
	Joint Opposite(Joint joint);

	// A chain of the loose joints: each point where a joint sits, from its parent (the first from
	// `Root`), and where the last one ends.
	struct Chain
	{
		Joint Root = Head;
		std::vector<glm::vec3> Points; // Relative to Root as it stands upright; joints + 1 of them.
		float Stiff = 90.0f;   // How hard it goes back to its shape (1 / s^2).
		float Damp = 9.0f;	   // 1 / s.
		float Weight = 0.35f;  // How much it hangs.
		float Most = 0.9f;	   // Radians a joint may bend from its shape.
		enum class Life : std::uint8_t
		{
			None,
			Wave,	// A tail: sways slowly on its own.
			Wing,	// Folds and beats with Figure::Wings.
			Ear,	// Twitches.
			Writhe, // Tentacles.
		} Alive = Life::None;
		float Body = 0.0f; // Cloth over the back or the belly stays this far out from the middle of the trunk (0: may pass through),
		float Legs = 0.0f; // and this far from the middle of a thigh.
		int First = 0; // Its first joint, filled in by MakeSkeleton.
	};

	// A character's proportions, metres.
	struct Build
	{
		float Thigh = 0.42f;
		float Shin = 0.42f;
		float Ankle = 0.1f;	 // Height of the ankle joint.
		float HipWide = 0.11f; // Half.
		float Waist = 0.14f; // Pelvis to spine.
		float Belly = 0.2f;	 // Spine to chest.
		float Bust = 0.22f;	 // Chest to neck.
		float Neck = 0.09f;	 // Neck to head.
		float ShoulderWide = 0.22f; // Half, to the arm joint.
		float ShoulderUp = 0.14f;	// The arm joint over the chest joint.
		float UpperArm = 0.29f;
		float Forearm = 0.27f;
		float Palm = 0.09f;	 // Wrist to the knuckles.
		float Instep = 0.15f; // Ankle to the ball of the foot.
		float Toes = 0.09f;	 // From there to the tip.
		float Heel = 0.08f;	 // Behind the ankle.
		glm::vec3 Eye{ 0.05f, 0.1f, -0.09f }; // The right one, from the head joint.
		float HeadUp = 0.12f;	 // Its middle over the head joint, and about how big it is.
		float HeadRadius = 0.13f;
		float BodyRadius = 0.15f; // Round the chest and hips: what lies on the ground.
		float HandRadius = 0.05f;
		float HeadSize = 1.0f; // Everything on the head joint, Eye, HeadUp and HeadRadius with it, times this.
		float Hunch = 0.0f;	 // Degrees the back bends when standing.
		float Stoop = 0.0f;	 // Degrees the knees never quite straighten.
		float ArmsOut = 6.0f; // Degrees the arms are kept off a wide body.
		float LegsOut = 2.0f;

		float Leg() const { return Thigh + Shin; }

		float HipHeight() const { return Thigh + Shin + Ankle; }
	};

	struct Skeleton
	{
		Build Body;
		std::vector<Chain> Chains;
		int Count = CoreJoints;
		std::array<std::int16_t, MostJoints> Parent{};
		std::array<glm::vec3, MostJoints> Offset{};	  // From the parent, limbs hanging, everything upright.
		std::array<glm::mat4, MostJoints> Sculpted{}; // The joints in the pose the figure is modelled in.
		std::array<glm::mat4, MostJoints> Unsculpt{}; // Their inverses.
		float Height = 1.8f; // To the top of the head.
	};

	Skeleton MakeSkeleton(const Build& build, std::vector<Chain> chains);

	// --- Poses ------------------------------------------------------------------------------------

	// Degrees, as said: zero stands to attention, positive as named. Everything with a side is
	// mirrored, so the same numbers do the same on either.
	struct ArmPose
	{
		float Swing = 0.0f; // Forward.
		float Raise = 0.0f; // Out to the side.
		float Twist = 0.0f; // Turns the elbow's bend inward (across the body).
		float Elbow = 0.0f;
		float Roll = 0.0f;	// Of the forearm: palm inward to palm forward.
		float Wrist = 0.0f; // Bent to the palm.
		float Curl = 0.0f;	// Fingers: 0 flat, 90 a fist.
		float Shrug = 0.0f;
	};

	struct LegPose
	{
		float Swing = 0.0f;	 // Forward.
		float Spread = 0.0f; // Out to the side.
		float Twist = 0.0f;	 // Toes outward.
		float Knee = 0.0f;	 // Bent.
		float Point = 0.0f;	 // Toes down.
		float Toe = 0.0f;	 // Toes bent up.
		float Stand = 0.0f;	 // 1: this foot is on the ground and stays where it is.
	};

	struct Figure
	{
		glm::vec3 Turn{ 0.0f };	 // Of the whole body about its hips: yaw to its left, pitch forward, roll to its right.
		glm::vec3 Shift{ 0.0f }; // Of the hips: right, up, forward, in leg lengths.
		glm::vec3 Hips{ 0.0f };	 // Of the pelvis alone: twist to the left, tip forward, tip to the right.
		glm::vec3 Spine{ 0.0f }; // Bent forward, twisted to the left, bent to the right.
		glm::vec3 Chest{ 0.0f };
		glm::vec3 Head{ 0.0f };	 // Nodded forward, turned left, tipped right; shared with the neck.
		ArmPose LeftArm;
		ArmPose RightArm;
		LegPose LeftLeg;
		LegPose RightLeg;
		float Mouth = 0.0f; // 0 shut .. 1 wide open.
		float Lids = 0.12f; // 0 wide open .. 1 shut.
		float Brow = 0.0f;	// -1 worried .. 1 furious.
		float Wings = 0.0f; // 0 folded .. 1 spread, past that beating up.
	};

	inline constexpr int FigureChannels = sizeof(Figure) / sizeof(float);
	static_assert(sizeof(Figure) == FigureChannels * sizeof(float));

	inline float* Channels(Figure& figure) { return reinterpret_cast<float*>(&figure); }

	inline const float* Channels(const Figure& figure) { return reinterpret_cast<const float*>(&figure); }

	Figure Mix(const Figure& a, const Figure& b, float t);
	using SuperStrikers::Mix; // Of numbers.

	// Left for right.
	Figure Mirror(const Figure& figure);

	// Joints turned from upright, and where the hips are: what everything is blended in.
	struct Pose
	{
		std::array<glm::quat, CoreJoints> Turn;
		glm::vec3 Hips{ 0.0f }; // Model space.
		float Wings = 0.0f;

		Pose();
	};

	Pose ToPose(const Skeleton& skeleton, const Figure& figure);

	using Joints = std::array<glm::mat4, MostJoints>;

	// Model space. The loose joints stay in their shape (Swinging moves them).
	void ComputeJoints(const Skeleton& skeleton, const Pose& pose, Joints& out);

	// The ankle to `ankle` (model space) by hip and knee, the foot turned as `foot` (its rotation in
	// model space). `out` holds the joints of the pose before and after.
	void ReachLeg(const Skeleton& skeleton, Pose& pose, Joints& joints, bool right, const glm::vec3& ankle, const glm::quat& foot, float weight);

	// The palm to `palm`, the elbow kept on the side it is.
	void ReachArm(const Skeleton& skeleton, Pose& pose, Joints& joints, bool right, const glm::vec3& palm, float weight);

	// The loose joints: each springs back to where its parent carries it, late and past it.
	class Swinging
	{

	  public:

		void Reset() { ready = false; }

		// `world` puts the figure where it stands; `time` drives what lives by itself.
		void Update(const Skeleton& skeleton, Joints& joints, const glm::mat4& world, float scale, float dt, float time, float wings, float excite);

	  private:

		std::array<glm::vec3, ExtraJoints> tip{}; // World: where each joint's far end is.
		std::array<glm::vec3, ExtraJoints> speed{};
		std::array<glm::vec3, ExtraJoints> home{}; // Where it would have been, the last time.
		bool ready = false;

	};

	// Rows of joint x inverse of the sculpted joint, as the renderer's palettes are.
	void ComputePalette(const Skeleton& skeleton, const Joints& joints, std::vector<std::array<float, 12>>& palette);

	// The turn that takes direction `from` to `to` (both unit).
	glm::quat TurnBetween(const glm::vec3& from, const glm::vec3& to);

	glm::quat AboutX(float degrees);
	glm::quat AboutY(float degrees);
	glm::quat AboutZ(float degrees);

} // namespace SuperStrikers::Art
