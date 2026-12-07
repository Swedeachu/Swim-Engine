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

		void Spawn(Engine::Scene& scene, BodyStyle style, const glm::vec3& paint, const std::string& paintKey);

		void Destroy(Engine::Scene& scene);

		// `position`: the ground under the car's centre.
		void Place(Engine::Scene& scene, const glm::vec3& position, const glm::quat& rotation);

		bool Valid() const { return body != entt::null; }

		BodyStyle Style() const { return style; }

	  private:

		BodyStyle style = BodyStyle::Coupe;
		entt::entity body = entt::null;
		std::array<entt::entity, 4> wheels{ entt::null, entt::null, entt::null, entt::null };
	};

} // namespace Game::Racing
