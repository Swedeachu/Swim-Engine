#pragma once

#include "Engine/Systems/Physics/Ragdoll.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// Drivers thrown out through the windscreen of the hardest wrecks: engine ragdolls (the same on
// Jolt and PhysX) drawn with the parts of a model, that tumble down the road and lie there for a few
// seconds. Only a handful at a time; they touch the road and walls, never the cars.
namespace TakedownRush
{

	class RaceCar;

	class RaceDrivers
	{

	  public:

		void Start();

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
		bool started = false;
	};

} // namespace TakedownRush
