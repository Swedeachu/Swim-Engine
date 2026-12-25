#pragma once

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Audio/SceneAudio.h"
#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Renderer/Vfx/VfxDirector.h"

#include <deque>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <vector>

namespace WaterPlayground
{

	// Open sea to play with. Left click: an explosion that throws what is near it. F: drops another
	// floating object. 1 / 2 / 3: calm, windy, storm. Needs a Sea in the scene; whatever floats in
	// there is thrown and splashes.
	class Playground : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		std::vector<Engine::EntityRef> Drops; // What F drops, one after the other: copies of these.
		float DropHeight = 4.0f;
		int MostFloaters = 60;
		float BlastRadius = 14.0f;
		float BlastSpeed = 20.0f;
		float ExplosionSize = 5.0f;
		float ExplosionBrightness = 1.4f;
		float CalmWind = 4.0f;
		float WindyWind = 10.0f;
		float StormWind = 19.0f;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

		void OnPause() override { sounds.SetPaused(true); }

		void OnResume() override { sounds.SetPaused(false); }

		void Explode(const glm::vec3& position);

		void Drop(const glm::vec3& position);

		std::size_t GetFloaterCount() const { return floaters.size(); }

	  private:

		// What is dropped, as it was when the scene began.
		struct Model
		{
			Engine::MeshRenderer Mesh;
			Engine::Rigidbody Body;
			glm::vec3 Scale{ 1.0f };
		};

		// Long, steady reflections on the water and sharp shadows of what floats on it.
		void ApplyRendering();

		// Where the pointer's ray meets an object or the sea.
		std::optional<glm::vec3> PointUnderMouse() const;

		// The sea and the wind as strong as they are, and what falls into the water.
		void UpdateSounds(float dt);

		std::optional<Engine::RenderSettings> saved; // From before, put back on exit.
		std::unique_ptr<Engine::UiPage> help;		 // The keys.
		std::vector<Model> models;
		std::shared_ptr<Engine::PyroVolumes> pyro;
		std::unique_ptr<Engine::VfxDirector> effects;
		std::deque<entt::entity> floaters;
		std::set<entt::entity> wet; // Floaters already in the water.
		Engine::SceneAudio sounds;
		Engine::SceneAudio::LoopId calmLoop = 0;
		Engine::SceneAudio::LoopId stormLoop = 0;
		Engine::SceneAudio::LoopId windLoop = 0;
		float storm = 0.0f; // Follows the wind speed, 0 to 1.
		std::uint32_t explosions = 0;
		std::uint32_t dropped = 0;
		std::mt19937 random{ 77u };

	};

} // namespace WaterPlayground
