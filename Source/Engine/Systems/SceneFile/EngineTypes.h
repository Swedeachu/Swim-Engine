#pragma once

#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/PostProcess/PostProcessSettings.h"

#include <glm/glm.hpp>

namespace Engine
{

	class SceneDocument;
	struct EntityRecord;

	// The scene settings every scene has.
	struct SceneSky
	{
		bool ShowSky = true;
		glm::vec3 Zenith{ 0.18f, 0.36f, 0.85f };
		glm::vec3 Horizon{ 0.75f, 0.82f, 0.95f };
		glm::vec3 Ground{ 0.22f, 0.2f, 0.18f };
		float Intensity = 1.0f;
		float SunSize = 48.0f;
		float GroundFalloff = 2.0f;
		bool OwnGround = false; // GroundSeen instead of Ground below the horizon.
		glm::vec3 GroundSeen{ 0.22f, 0.2f, 0.18f };
		float Light = 1.0f; // Of the sky on the scene, without changing how it looks.
		glm::vec3 Background{ 0.02f, 0.02f, 0.025f }; // Without the sky.
		float Clouds = 0.0f;
		AssetPath Picture; // SceneContent::SetSkyPicture.
		float PictureLight = 1.0f;
		bool Fog = false;
		float FogDensity = 0.01f;
		glm::vec3 FogColor{ 0.5f, 0.6f, 0.7f };
		glm::vec3 FogSunColor{ 0.0f, 0.0f, 0.0f };
		float FogHeightFalloff = 0.1f;
		float FogBaseHeight = 0.0f;
		float FogStart = 0.0f;
		float FogReach = 1000.0f;
	};

	struct SceneLookSettings
	{
		glm::vec3 Ambient{ 0.015f, 0.017f, 0.02f };
		float MinimumLight = 0.0f;
		bool AutoExposure = false;
		float FixedExposure = 0.0f; // EV100, when it is not automatic.
		Swim::Render::ToneMapper ToneCurve = Swim::Render::ToneMapper::PbrNeutral;
		float Exposure = 0.0f; // Stops.
		float Bloom = 0.04f;
		float BloomThreshold = 1.0f;
		float Contrast = 1.0f;
		float Saturation = 1.0f;
		float Vignette = 0.0f;
	};

	// Turns its entity.
	class Rotator : public Behavior
	{

	  public:

		using Behavior::Behavior;

		glm::vec3 DegreesPerSecond{ 0.0f, 45.0f, 0.0f };
		bool InWorld = true; // About the world's axes, else its own.

		void Update(double dt) override;

	};

	// Moves its entity to and fro about where it stood.
	class Oscillator : public Behavior
	{

	  public:

		using Behavior::Behavior;

		glm::vec3 Travel{ 0.0f, 0.5f, 0.0f }; // To each side.
		float Seconds = 2.0f;				  // There and back.
		float Phase = 0.0f;					  // 0..1.

		int Init() override;

		void Update(double dt) override;

	  private:

		glm::vec3 home{ 0.0f };
		double time = 0.0;

	};

	// The engine's own components, settings, material files and behaviours. Call it first on a
	// registry; a game adds its own after.
	void RegisterEngineTypes(TypeRegistry& types);

	// The entity a reference points at, or null.
	entt::entity ResolveEntity(const Scene& scene, EntityRef reference);

	// For code that works from a scene as data (SceneBuilder). A component of the entity as the
	// game's own type, which must be the one registered under that name; false when it has none.
	bool ReadComponent(const TypeRegistry& types, const EntityRecord& entity, std::string_view name, void* out);

	// Where the entity stands in the world, with everything above it.
	glm::mat4 GetWorldMatrix(const SceneDocument& document, const EntityRecord& entity);

	// The visible sun follows the scene's first directional light. Call once a frame.
	void UpdateSceneSun(Scene& scene);

	// All that follows the entities of a scene file each frame: the sun, the seas and the interfaces.
	void UpdateSceneWorld(Scene& scene, double seconds = 0.0);

} // namespace Engine
