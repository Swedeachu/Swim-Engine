#pragma once

#include "Art/CastRig.h"

#include <array>

// The body as a body: heads, limbs and a trunk with weight, held together at the joints. Hit, it is
// thrown about by what hit it and comes down as it falls, not as somebody once drew it; the drawn
// pose is what its muscles want, weakly on the way down and firmly while it stands. Nothing of it
// goes back into the match.
namespace SuperStrikers::Art
{

	class Tumble
	{

	  public:

		struct Push
		{
			glm::vec3 Blow{ 0.0f }; // World, m/s; none if zero.
			glm::vec3 Where{ 0.0f }; // World: where it landed.
			glm::vec3 Shifted{ 0.0f }; // World: how far the figure was put somewhere else, not moved.
			bool Falls = false; // Off the feet: all of it is the body's.
		};

		void Reset() { ready = false; }

		// Takes the pose the figure should be in and leaves the one it is in. dt in seconds; `ground` in world metres.
		void Update(const Skeleton& skeleton, Pose& pose, Joints& joints, const glm::mat4& world, float scale, float dt, float ground, const Push& push);

		// How much of the body is not the pose's: 0..1.
		float Weight() const { return weight; }

	  private:

		static constexpr int Points = 18;

		std::array<glm::vec3, Points> at{}; // World.
		std::array<glm::vec3, Points> speed{};
		std::array<glm::vec3, Points> want{}; // Where the pose has them, and had them.
		float weight = 0.0f;
		float falling = 0.0f; // 1 while it goes down, less as it lies there.
		float since = 10.0f;  // Seconds since the last blow.
		bool ready = false;

	};

	// No hip, knee or ankle past where one goes. `pose` and `joints` before and after; a leg that kicks
	// (left, right: 0..1) goes as far as anybody's can. How far, in degrees, the worst was off.
	float KeepLegs(const Skeleton& skeleton, Pose& pose, Joints& joints, const std::array<float, 2>& kicks = {});

} // namespace SuperStrikers::Art
