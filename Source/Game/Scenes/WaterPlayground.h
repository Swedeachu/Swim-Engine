#pragma once

#include "Engine/Systems/Physics/PhysicsBuoyancy.h"
#include "Engine/Systems/Renderer/Features/Ocean.h"
#include "Engine/Systems/Renderer/Vfx/VfxDirector.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/PauseMenu.h"
#include "Engine/Systems/Audio/SceneAudio.h"
#include "Engine/Systems/Scene/SceneLook.h"

#include <deque>
#include <memory>
#include <optional>
#include <random>
#include <set>

namespace Game
{

	// Open sea to play with. Left click: an explosion that throws what is near it. F: a
	// floating object. 1 / 2 / 3: calm, windy, storm. Right mouse + WASD: fly.
	// Escape: pause.
	class WaterPlayground : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void BuildHelp();

		// Where the pointer's ray meets an object or the sea.
		std::optional<glm::vec3> PointUnderMouse() const;

		void Explode(const glm::vec3& position);

		void SpawnFloater(const glm::vec3& position);

		// The sea and the wind as strong as they are, and what falls into the water.
		void UpdateSounds(float dt);

		Engine::SceneLook look;
		Engine::PauseMenu pause;
		// The features outlive visits: the GPU may still be using them when the scene exits.
		std::shared_ptr<Engine::OceanSurface> ocean;
		std::shared_ptr<Engine::PyroVolumes> pyro;
		std::unique_ptr<Engine::VfxDirector> effects;
		Engine::FluidVolumeHandle fluid;
		std::deque<entt::entity> floaters;
		std::set<entt::entity> wet; // Floaters already in the water.
		Engine::SceneAudio sounds;
		Engine::SceneAudio::LoopId calmLoop = 0;
		Engine::SceneAudio::LoopId stormLoop = 0;
		Engine::SceneAudio::LoopId windLoop = 0;
		float storm = 0.0f; // Follows the wind speed, 0 to 1.
		std::uint32_t explosions = 0;
		std::uint32_t spawned = 0;
		std::mt19937 random{ 77u };

	};

} // namespace Game
