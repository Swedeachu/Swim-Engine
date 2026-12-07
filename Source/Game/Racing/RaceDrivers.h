#pragma once

#include "Engine/Systems/Physics/Ragdoll.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// Drivers thrown out through the windscreen of the hardest wrecks: engine ragdolls (the same on
// Jolt and PhysX) drawn as capsules, that tumble down the road and lie there for a few
// seconds. Only a handful at a time; they touch the road and walls, never the cars.
namespace Game::Racing
{

	class RaceCar;

	class RaceDrivers
	{

	  public:

		void Start(Engine::Scene& scene);

		void Stop(Engine::Scene& scene);

		// Throws `car`'s driver out of the front of the car.
		void Eject(Engine::Scene& scene, const RaceCar& car);

		// Moves the drawn parts onto the bodies and clears the old ones.
		void Update(Engine::Scene& scene, float dt);

		int Count() const { return static_cast<int>(drivers.size()); }

	  private:

		struct Driver
		{
			Engine::Ragdoll Body;
			std::array<entt::entity, Engine::Ragdoll::PartCount> Parts{};
			float Age = 0.0f;
		};

		void Remove(Engine::Scene& scene, Driver& driver);

		std::vector<Driver> drivers;
		std::uint32_t suit = 0;
		std::uint32_t helmet = 0;
		bool started = false;
	};

} // namespace Game::Racing
