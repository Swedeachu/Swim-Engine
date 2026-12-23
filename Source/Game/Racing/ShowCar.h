#pragma once

#include "Game/Racing/RaceTypes.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <string>

namespace Engine
{
	class Scene;
} // namespace Engine

// A car to look at (the garage turntable, the podium): the body and its wheels, no physics.
namespace Game::Racing
{

	class ShowCar
	{

	  public:

		void Spawn(Engine::Scene& scene, BodyStyle style, const CarLook& look);

		void Destroy(Engine::Scene& scene);

		// `position`: the ground under the car's centre.
		// `wheelSpin`: the wheels' roll angle (radians; see SpinWheel).
		void Place(Engine::Scene& scene, const glm::vec3& position, const glm::quat& rotation, float wheelSpin = 0.0f);

		// The next car spawned mirrors what stands round it (a reflection probe of its own).
		void SetMirrors(bool on) { mirrors = on; }

		bool Valid() const { return body != entt::null; }

		BodyStyle Style() const { return style; }

	  private:

		BodyStyle style = BodyStyle::Coupe;
		entt::entity body = entt::null;
		std::array<entt::entity, 4> wheels{ entt::null, entt::null, entt::null, entt::null };
		// The last pose it was placed at: a respawned car (new model or paint) takes it over in the
		// same frame, so the swap never shows the new car at the origin or a stale one.
		bool mirrors = false;
		bool placed = false;
		bool hidden = false; // Spawned but not placed yet: drawn from the first Place on.
		glm::vec3 lastPosition{ 0.0f };
		glm::quat lastRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		float lastSpin = 0.0f;
	};

} // namespace Game::Racing
