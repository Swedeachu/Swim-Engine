#pragma once

#include "Engine/Systems/Entity/Behavior.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <random>
#include <vector>

namespace Sandbox
{

	// Moves a crowd of entities (the coloured lights in the Sponza atrium) around inside an
	// axis-aligned box: each one steers smoothly toward a random target in the box at its
	// own speed and picks a new target when it gets close. One behaviour drives them all
	// (no per-light behaviour overhead). Simulation time: the swarm freezes while paused.
	class LightSwarm : public Engine::Behavior
	{

	  public:

		// What a scene file says of it.
		struct Settings
		{
			glm::vec3 BoxMin{ -10.5f, 0.42f, -56.2f };
			glm::vec3 BoxMax{ 9.9f, 9.42f, -48.1f };
			float MinSpeed = 0.9f; // Metres per second.
			float MaxSpeed = 3.2f;
			float Steering = 1.6f; // How quickly the velocity turns toward the target (1/s).
			float ArriveRadius = 0.8f;
			std::uint32_t Seed = 20260926u;
		};

		using Behavior::Behavior;

		Settings Swarm;
		std::uint32_t Count = 256;

		// Makes the lights, with a glowing orb each.
		int Init() override;

		// Adds an entity with a Transform; its current position is kept (clamped into the box).
		void Add(entt::entity member);

		void Update(double dt) override;

		std::size_t GetCount() const { return members.size(); }

		const Settings& GetSettings() const { return Swarm; }

		// One integration step of a member (tests use it directly). Returns the new position.
		static glm::vec3 Step(
			const Settings& settings, glm::vec3 position, glm::vec3& velocity, const glm::vec3& target, float speed, float dt);

	  private:

		struct Member
		{
			entt::entity Entity = entt::null;
			glm::vec3 Velocity{ 0.0f };
			glm::vec3 Target{ 0.0f };
			float Speed = 1.0f;
		};

		glm::vec3 RandomPoint();

		std::vector<Member> members;
		std::mt19937 random;

	};

} // namespace Sandbox
