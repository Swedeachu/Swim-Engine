#pragma once

#include "Engine/Runtime/Spawning.h"
#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Physics/PhysicsBuoyancy.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/Features/CameraEffects.h"
#include "Engine/Systems/Renderer/Features/CelestialSky.h"
#include "Engine/Systems/Renderer/Features/GravitationalLensing.h"
#include "Engine/Systems/Renderer/Features/LensFlare.h"
#include "Engine/Systems/Renderer/Features/Ocean.h"
#include "Engine/Systems/Renderer/Features/Outline.h"
#include "Engine/Systems/Renderer/Features/SunShafts.h"
#include "Engine/Systems/Renderer/Features/VolumetricClouds.h"
#include "Engine/Systems/Renderer/Features/WaveWater.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/UiDocument.h"
#include "Features/BoxField.h"
#include "Features/CullDemo.h"
#include "Features/WaterDemo.h"
#include "SandboxTags.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace Swim::Commands
{
	class CommandRegistry;
}

namespace Sandbox
{

	class BallShooter;
	class ReflectionLabFloor;

	// What the sandbox does beside standing there: Scenes/Sandbox.swimscene has every playground
	// (the gallery, the hall, glass, physics toys, particles, tentacles, Sponza, the reflection lab,
	// the black hole), and this behaviour on one of its entities the rest: renderer features, the
	// panel, throwing things in, the commands (DirectorCommands.cpp) and the switches for profiling.
	class Director : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		// Entities of the scene that it works with.
		Engine::EntityRef Sun;
		Engine::EntityRef Camera;
		Engine::EntityRef Shooter;
		Engine::EntityRef Hole;
		Engine::EntityRef LabFloor;
		Engine::EntityRef Swarm;
		Engine::EntityRef Views;	 // Each entity under it is a view: number keys, the panel, sandbox.view.
		Engine::EntityRef InfoPanel; // Where the panel in the world stands.
		glm::vec3 DropPoint{ 0.0f, 0.0f, 10.0f }; // Balls rain over it.
		float CloudCoverage = 0.5f;
		bool Boxes = true; // The field of boxes that is made and culled on the GPU.

		// The one that runs, or null.
		static Director* Current();

		int Awake() override;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

		// The panel and the clock on it go on while the game is paused.
		bool UsesRealTime() const override { return true; }

		// Physics playground.
		void RecordImpact(float impulse, const glm::vec3& position);

		std::uint64_t GetImpacts() const { return impacts; }

		// Balls inside the sound zone (trigger demo).
		std::uint32_t GetZoneOccupants() const { return zoneOccupants; }

		float GetStrongestImpact() const { return strongestImpact; }

		void SpawnBalls(std::uint32_t count);

		void SetRainBalls(bool value) { rainBalls = value; }

		bool GetRainBalls() const { return rainBalls; }

		// A dynamic primitive dropped in front of the camera (or at the playground).
		entt::entity SpawnPrimitive(Engine::BuiltinMesh mesh);

		// Wave water (Engine::WaveWater) over a rectangle (half size 0: endless) with a matching
		// physics fluid volume; off removes both.
		void SetWaves(bool on, glm::vec2 center, float halfSize, float height, float amplitude);

		void SetOcean(bool on, float height, float windSpeed);

		// Buoyant boxes, balls and capsule figures thrown onto the wave water around a point.
		void SpawnFloaters(std::uint32_t count, glm::vec3 around);

		// A field of crossed, alpha-tested, two-sided pixel-art flower cards from 8 m to `far` m
		// along the view (clear texels white, the worst case for mip bleed and specular).
		void SpawnCutouts(float far);

		BallShooter* GetShooter() const;

		// Turns the scene's sun. Below the horizon it is night.
		void SetSunAngles(float elevationDegrees, float azimuthDegrees);

		float GetSunElevation() const { return sunElevation; }

		float GetSunAzimuth() const { return sunAzimuth; }

		// The document on the panel in the world and its body label (the HUD updates it).
		const std::shared_ptr<Swim::UI::UiDocument>& GetInfoDocument() const { return infoDocument; }

		Swim::UI::UiNodeId GetInfoBody() const { return infoBody; }

		Swim::UI::UiNodeId GetInfoButton() const { return infoButton; }

		std::uint32_t GetBookmarkCount() const { return static_cast<std::uint32_t>(views.size()); }

		std::string GetBookmarkName(std::uint32_t index) const;

		bool GoToBookmark(std::uint32_t index);

		std::uint32_t GetLastBookmark() const { return lastBookmark; }

		entt::entity GetSwarmController() const { return Find(Swarm); }

		// The renderer features it adds.
		Engine::VolumetricClouds* GetClouds() const { return clouds.get(); }

		Engine::SunShafts* GetSunShafts() const { return sunShafts.get(); }

		Engine::LensFlare* GetLensFlare() const { return lensFlare.get(); }

		// The camera (Camera/Post tab, "sandbox.camera <preset>"): depth of field, lens and
		// sensor features, and presets that derive them and the grading from a CameraLook.
		Engine::DepthOfField* GetDepthOfField() const { return depthOfField.get(); }

		Engine::CameraLens* GetCameraLens() const { return cameraLens.get(); }

		Engine::FilmSensor* GetFilmSensor() const { return filmSensor.get(); }

		void ApplyCameraPreset(Engine::CameraPreset preset);

		Engine::CameraPreset GetCameraPreset() const { return cameraPreset; }

		// The feature that the black hole's entity drives.
		Engine::GravitationalLensing* GetLensing() const { return lensing.get(); }

		entt::entity GetBlackHole() const { return Find(Hole); }

		// The control panel tab the HUD shows (the "sandbox.tab" command sets it):
		// Simulation, Rendering, Camera/Post, Scene.
		static constexpr std::uint32_t TabCount = 4;

		void RequestTab(std::uint32_t tab) { requestedTab = tab; }

		std::uint32_t GetRequestedTab() const { return requestedTab; }

		// All of its interface on/off: the HUD and every canvas in the world (C, or "sandbox.hud 0|1").
		void SetHudVisible(bool value) { hudVisible = value; }

		bool IsHudVisible() const { return hudVisible; }

		ReflectionLabFloor* GetLabFloor() const;

		// Hides (or shows) every entity with `tag`: meshes and lights (the scene.* toggles).
		void SetGroupShown(Engine::TagId tag, bool shown);

		bool IsGroupShown(Engine::TagId tag) const;

		// The console's sandbox.* commands. One that is typed before the scene runs waits for it.
		static void RegisterCommands(Swim::Commands::CommandRegistry& commands);

	  private:

		using Arguments = std::vector<std::string>;
		using Handler = std::function<void(Director& director, const Arguments& arguments)>;

		static void Register(Swim::Commands::CommandRegistry& commands, const std::string& name, Handler handler);

		static void RegisterEffectCommands(Swim::Commands::CommandRegistry& commands);

		static void RegisterOutlineCommands(Swim::Commands::CommandRegistry& commands);

		static void RegisterWaterCommands(Swim::Commands::CommandRegistry& commands);

		static void RegisterSkyCommands(Swim::Commands::CommandRegistry& commands);

		static void RegisterReflectionCommands(Swim::Commands::CommandRegistry& commands);

		static void RegisterViewCommands(Swim::Commands::CommandRegistry& commands);

		entt::entity Find(Engine::EntityRef reference) const;

		// How the scene is rendered, beyond the sky and look in its file.
		void ApplyRendering(Engine::RenderSettings& settings);

		void AddFeatures();

		void ReadSun();

		void BuildInfoPanel();

		void BuildSounds();

		void RegisterProfilingToggles();

		void SpawnBallAt(const glm::vec3& position, const glm::vec3& velocity);

		void PlayImpactSound(float impulse, const glm::vec3& position);

		std::optional<Engine::RenderSettings> saved; // From before, put back on exit.
		std::vector<std::shared_ptr<Engine::RenderFeature>> features;
		std::vector<entt::entity> views;
		entt::entity showcase = entt::null; // "sandbox.showcase" (UiShowcase).
		std::shared_ptr<Swim::UI::UiDocument> infoDocument;
		Swim::UI::UiNodeId infoBody;
		Swim::UI::UiNodeId infoButton;
		float sunElevation = 62.0f;
		float sunAzimuth = 35.0f;
		float contrast = 1.0f; // The scene's own, which the camera presets scale.
		float saturation = 1.0f;
		bool rainBalls = false;
		float rainTimer = 0.0f;
		std::uint64_t impacts = 0;
		float strongestImpact = 0.0f;
		std::uint64_t spawned = 0;
		std::uint32_t zoneOccupants = 0;
		Engine::EventSubscription zoneSubscription;
		std::uint32_t requestedTab = UINT32_MAX;
		bool hudVisible = true;
		bool ready = false; // Init is done: commands reach it.
		std::uint32_t lastBookmark = 0;
		std::shared_ptr<Engine::VolumetricClouds> clouds;
		std::shared_ptr<Engine::SunShafts> sunShafts;
		std::shared_ptr<Engine::LensFlare> lensFlare;
		std::shared_ptr<Engine::DepthOfField> depthOfField;
		std::shared_ptr<Engine::CameraLens> cameraLens;
		std::shared_ptr<Engine::FilmSensor> filmSensor;
		std::shared_ptr<Engine::GravitationalLensing> lensing;
		std::shared_ptr<BoxField> boxField;
		std::shared_ptr<Engine::Outline> outline;
		std::shared_ptr<WaterDemo> water;
		std::shared_ptr<Engine::WaveWater> waveWater;
		std::shared_ptr<Engine::OceanSurface> ocean;
		Engine::FluidVolumeHandle waveFluid;
		std::shared_ptr<CullDemo> cullDemo;
		std::shared_ptr<Engine::CelestialSky> celestial;
		std::unordered_map<std::uint32_t, bool> hiddenGroups; // TagId::Value -> hidden.
		bool swarmMotion = true;
		Engine::CameraPreset cameraPreset = Engine::CameraPreset::Off;
		std::mt19937 random{ 1234u };

	};

} // namespace Sandbox
