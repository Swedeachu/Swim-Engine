#pragma once

#include "Engine/Systems/Entity/Behavior.h"

#include <glm/glm.hpp>

namespace Sandbox
{

	// Moves its entity on a level circle around where the scene file has it.
	class Orbit : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		float Radius = 4.0f;
		float Speed = 0.35f; // Radians per second; less than nothing goes the other way.
		float Rise = 0.4f;	 // Metres up and down, twice a round.
		float Phase = 0.0f;	 // Radians, where it starts.

		int Init() override;

		void Update(double dt) override;

	  private:

		glm::vec3 center{ 0.0f };
		float angle = 0.0f;

	};

	// Destroys its entity after a number of simulated seconds (projectiles, bursts).
	class Lifetime : public Engine::Behavior
	{

	  public:

		Lifetime(Engine::Scene* scene, entt::entity owner, float seconds);

		void Update(double dt) override;

		float GetRemaining() const { return remaining; }

	  private:

		float remaining;
		bool queued = false;

	};

} // namespace Sandbox
