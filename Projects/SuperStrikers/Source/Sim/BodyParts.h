#pragma once

#include "Sim/MatchTypes.h"
#include "Sim/SimMath.h"

#include <array>

// A player as the ball and other players meet one: a head, a trunk, arms and legs where the body is
// at that moment, each a rounded rod with a speed of its own. Nobody is a pillar: the ball goes
// between the legs, over a slide and past an elbow, and comes off a shin otherwise than off a chest.
namespace SuperStrikers
{

	enum class Part : std::uint8_t
	{
		Head,
		Trunk,
		Hips,
		ArmL,
		ArmR,
		LegL,  // Hip to knee.
		LegR,
		ShinL, // Knee to toe.
		ShinR,
		Count
	};

	inline constexpr int PartCount = static_cast<int>(Part::Count);

	struct Limb
	{
		Part Which = Part::Trunk;
		glm::vec3 From{ 0.0f }; // World.
		glm::vec3 To{ 0.0f };
		float Radius = 0.1f;
		glm::vec3 Speed{ 0.0f }; // Of its far end, over that of the player.
	};

	// What of a player says where the limbs are.
	struct BodyState
	{
		glm::vec2 At{ 0.0f };
		glm::vec2 Velocity{ 0.0f };
		glm::vec2 Way{ 1.0f, 0.0f }; // Of a lunge, a dive or a fall.
		float Height = 0.0f;
		float Heading = 0.0f;
		float Stride = 0.0f; // 0..1, from one right foot to the next.
		Action Doing = Action::Move;
		std::uint8_t Variant = 0;
		float Share = 0.0f;	  // Through the action.
		float Contact = 0.5f;
		bool RightFoot = true;
	};

	using Body = std::array<Limb, PartCount>;

	Body BodyOf(const BodyState& state);

	// The middle of what a kick or a header is made with, and how far from it a ball may be met: the
	// height of the forehead standing, and what a boot reaches.
	inline constexpr float BrowHeight = 1.66f;
	inline constexpr float HeadRadius = 0.15f;

	struct PartHit
	{
		const Limb* What = nullptr;
		float Share = 1.0f;		 // Of the way from `a` to `b` where it touched.
		glm::vec3 Normal{ 0.0f }; // Out of the limb.
		glm::vec3 Point{ 0.0f };  // The middle of the ball then.
		float Along = 0.0f;		 // 0 at From, 1 at To.
		float Depth = 0.0f;		 // How far in it already was.
	};

	// The first limb a ball that goes from `a` to `b` touches.
	bool FirstTouched(const Body& body, const glm::vec3& a, const glm::vec3& b, float radius, PartHit& hit);

	// The two limbs of two bodies that are deepest in each other. `normal` from one to two.
	bool DeepestPair(const Body& one, const Body& two, int& first, int& second, float& depth, glm::vec3& normal);

	// How much of the speed into it comes back off it, and how much of the speed along it is kept.
	float BounceOf(Part part);
	float SlideOf(Part part);

	const char* PartName(Part part);

} // namespace SuperStrikers
