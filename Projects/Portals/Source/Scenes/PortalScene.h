#pragma once

#include "Chambers/PortalArt.h"
#include "Chambers/PortalRules.h"

#include "Engine/Components/Light.h"
#include "Engine/Math/Spring.h"
#include "Engine/Runtime/PauseMenu.h"
#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Audio/SceneAudio.h"
#include "Engine/Systems/Portals/PortalSystem.h"
#include "Engine/Systems/Renderer/Features/AirWarps.h"
#include "Engine/Systems/Renderer/Features/EnergySurfaces.h"
#include "Engine/Systems/Renderer/Features/GelSurfaces.h"
#include "Engine/Systems/Renderer/Features/MurkSurfaces.h"
#include "Engine/Systems/Renderer/Features/Outline.h"
#include "Engine/Systems/Renderer/Particles/ParticleSettings.h"
#include "Engine/Systems/Renderer/Runtime/PrimitiveFigure.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Swim::Input
{

	class InputSystem;

}

namespace Portals
{

	// What the first-person portal scenes share: the player and their figure, the caster and
	// its bolts, the rifts, gel, loose props, the sounds, the HUD and the pause screen. Built on
	// PortalSystem and RenderPortals. A scene adds its world through the virtual functions.
	//
	//   left / right mouse   place the mint / magenta rift (aimed at one, it goes beside it)
	//   E                    pick up or drop, also through a rift; use what can be used
	//   WASD, Space, Shift   move, jump, crouch
	//   P                    close the rifts
	//   H                    fly through everything (Space up, Shift down)
	//   Escape               pause: the controls, resume, start over, main menu
	//
	// The sight's two bars light up while their rift fits where the view points, and the dots
	// below them while it is open.
	class PortalScene : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		void FixedUpdate(unsigned int tickThisSecond) override;

		int Exit() override;

	  protected:

		static constexpr std::size_t RiftCount = 2;
		static constexpr std::size_t RimLightCount = 12;
		static constexpr std::size_t CometCount = 3;

		// Something loose, with the copy drawn where it comes out of a rift.
		struct Prop
		{
			entt::entity Entity = entt::null;
			entt::entity Copy = entt::null;
			glm::vec3 Home{ 0.0f };
			glm::vec3 Scale{ 1.0f };
			bool Ball = false;
			float Mass = 1.0f;
			glm::vec3 Color{ 0.5f }; // Shown as it dissolves.
			float LastHit = -1.0f; // When it last made a sound.

			// The gel all over it, and what it looked like before.
			Engine::GelKind Coat = Gel::None;
			std::vector<std::uint32_t> Materials;

			std::optional<glm::vec3> LastVelocity; // Before the physics step, unless it was held.
			float LastBounce = -1.0f;
		};

		// --- What a scene provides ---

		virtual const char* GetTitle() const = 0;

		virtual const char* GetMusic() const = 0;

		// The first time it is entered.
		virtual void ApplyLook();

		virtual glm::vec3 GetSpawn() const = 0;

		// In degrees.
		virtual float GetSpawnYaw() const { return 0.0f; }

		// Adds what builds the world to the loader. The player steps in after it.
		virtual void LoadWorld() = 0;

		// Each fixed step, before the player moves.
		virtual void UpdateWorld(float dt) = 0;

		// Each frame, once the view is known.
		virtual void ShowWorld(float dt) { (void)dt; }

		virtual void LeaveWorld() {}

		virtual void UpdateWorldSounds() {}

		// One more line for the controls on the pause screen (null: none).
		virtual const char* GetExtraControl() const { return nullptr; }

		// While playing, once the shared keys are handled.
		virtual void HandleWorldInput(const Swim::Input::InputSystem& device) { (void)device; }

		// Fell out of the world, or into something that counts as that.
		virtual bool IsLost(const glm::vec3& center, float radius) const = 0;

		// The height of the water there, if there is any.
		virtual std::optional<float> FindWater(const glm::vec3& position) const
		{
			(void)position;
			return std::nullopt;
		}

		virtual glm::vec3 GetGroundVelocity(Engine::BodyHandle ground) const
		{
			(void)ground;
			return glm::vec3(0.0f);
		}

		virtual bool IsUsable(entt::entity entity) const
		{
			(void)entity;
			return false;
		}

		virtual void Use(entt::entity entity) { (void)entity; }

		// Roughly what one that can be used looks like, for its outline: triangles in its own space.
		virtual std::vector<std::array<float, 3>> GetUsableShape(entt::entity entity) const
		{
			(void)entity;
			return {};
		}

		// Where something that is no surface stops a rift shot: how far along (`direction` is a
		// unit vector), or nothing.
		virtual std::optional<float> BlockShot(const glm::vec3& origin, const glm::vec3& direction, float distance) const
		{
			(void)origin, (void)direction, (void)distance;
			return std::nullopt;
		}

		virtual const char* GetBodyStepSound(Engine::BodyHandle ground) const
		{
			(void)ground;
			return "step_metal";
		}

		// --- What scenes use ---

		// Its entity (null without a renderer, or drawn only); `surface` gets its PortalSystem
		// index. `material` replaces the kind's own.
		entt::entity AddPart(const Part& part, std::uint32_t* surface = nullptr, const std::uint32_t* material = nullptr);

		entt::entity AddLight(Engine::LightKind kind, const glm::vec3& position, const glm::vec3& direction, const glm::vec3& color,
			float intensity, float range, bool shadows);

		// `material` replaces the usual one.
		std::size_t AddProp(const std::string& name, bool ball, const glm::vec3& position, const glm::vec3& scale, float mass,
			const std::uint32_t* material = nullptr);

		// Something that is there already, with a mesh and a rigidbody.
		std::size_t AdoptProp(entt::entity entity, const glm::vec3& color);

		void RemoveProp(std::size_t index);

		// Removes it and shows it come apart, drifting on.
		void Dissolve(std::size_t index);

		void CloseRifts();

		// A unit builtin mesh, or nothing without a renderer.
		Engine::MeshLibrary::MeshHandle GetMesh(Engine::BuiltinMesh mesh) const;

		Engine::MeshLibrary::MeshHandle GetShape(std::string_view name) const; // PortalArt.h.

		// Gives it the look of a model of Models/Fittings, with `signal` in place of the material Signal.
		void Dress(entt::entity entity, std::string_view fitting, std::optional<std::uint32_t> signal = std::nullopt);

		std::uint32_t GetMaterial(std::string_view name) const; // Materials/<name>.swimmat.

		// Made here: for what glows in the colour of a chamber or a signal.
		std::uint32_t GetColored(const std::string& name, const glm::vec3& color, float metallic, float roughness,
			const glm::vec3& emissive = glm::vec3(0.0f)) const;

		entt::entity AddEmitter(const std::string& name, const Swim::Render::ParticleEmitterDesc& desc, bool emitting);

		// Where the player and the camera start, once the world is built.
		void StepIn();

		void Respawn();

		// Where something falls into the water, if there is any.
		void Splash(const glm::vec3& position, float size);

		// The view jolts a little: something hit the player.
		void ShakeView(float strength);

		bool HasRenderer() const;

		std::unique_ptr<Engine::PortalSystem> portals;
		std::unique_ptr<Engine::GelField> gel;
		std::unique_ptr<Engine::PortalCharacter> player;
		Engine::SceneAudio sounds;
		std::vector<Prop> props;
		// What is made of light. Cleared before ShowWorld, which adds the world's. Null
		// without a renderer. Outlives visits, as the outline does.
		std::shared_ptr<Engine::EnergySurfaces> energy;
		std::shared_ptr<Engine::GelSurfaces> gelSurfaces;
		// Also cleared before ShowWorld.
		std::shared_ptr<Engine::MurkSurfaces> murk;
		std::shared_ptr<Engine::AirWarps> warps;
		float time = 0.0f;

	  private:

		// What the view points at, for a rift.
		struct Aim
		{
			bool Hit = false;
			std::uint32_t Surface = Engine::PortalSystem::None;
			glm::vec3 Eye{ 0.0f };
			glm::vec3 To{ 0.0f };
			glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
			glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
		};

		// A bolt on its way. Its rift opens when it lands.
		struct Shot : Aim
		{
			bool Active = false;
			std::uint32_t Rift = 0;
			glm::vec3 From{ 0.0f };
			glm::vec3 Last{ 0.0f };
			float Age = 0.0f;
			float Flight = 0.1f;
			entt::entity Core = entt::null;
			entt::entity Trail = entt::null;
			entt::entity Light = entt::null;
		};

		// What is left of a prop that dissolved.
		struct Remains
		{
			glm::vec3 Position{ 0.0f };
			glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
			glm::vec3 Scale{ 1.0f };
			glm::vec3 Velocity{ 0.0f };
			glm::vec3 Spin{ 0.0f };
			glm::vec3 Color{ 0.5f };
			bool Ball = false;
			float Age = 0.0f;
			float Seed = 0.0f;
		};

		struct Impact
		{
			entt::entity Sparks = entt::null;
			entt::entity Ring = entt::null;
		};

		// What surrounds an open rift: its light and its particles.
		struct Rim
		{
			std::array<entt::entity, RimLightCount> Lights{};
			entt::entity Embers = entt::null;
			entt::entity Motes = entt::null;
			entt::entity Haze = entt::null;
			std::array<entt::entity, CometCount> Comets{}; // They run around the rim, trailing sparks.
			bool Placed = false;
		};

		struct Loops
		{
			Engine::SceneAudio::LoopId Wind = 0;
			Engine::SceneAudio::LoopId Roll = 0;
			Engine::SceneAudio::LoopId Hold = 0;
			std::array<Engine::SceneAudio::LoopId, RiftCount> Hums{};
		};

		// PortalScene.cpp.
		void RegisterCommands();

		void BuildFigure();

		void BuildHud();

		void ShowSight(std::size_t rift, bool fits, bool open);

		void SetMouseCaptured(bool captured);

		void HandleInput(bool paused);

		// E: uses, picks up or lets go.
		void Interact();

		void RespawnFallen();

		// Props bounce off bounce gel as the player does.
		void BounceProps(float dt);

		// Gel that lands on a prop, or that it lies in, covers all of it at once. White (or
		// none) takes it off.
		void CoatProp(Prop& prop, Engine::GelKind kind);

		// A blob that lands on a prop coats it, and knocks and spins it at once. Bounce gel
		// also makes it hop away from where it was hit.
		void HitProp(Prop& prop, const Engine::GelField::BodyHit& hit, bool isEcho);

		// What the last physics step did to coated props: bounce gel gives back what a hit
		// took, speed gel what friction took. Right after it, before anything else moves them.
		void MoveCoated(float dt);

		// At the end of a step, for MoveCoated.
		void NoteVelocities();

		void UpdateFigure(float dt);

		void UpdateCopies();

		void UpdateRifts(float dt);

		void UpdateHud(float dt);

		void StartSounds();

		void UpdateSounds(float dt);

		// Plays a phrase as a flight is about to get very fast.
		void UpdateFling();

		void HandleCollision(const Engine::SceneCollisionEvent& event);

		// The gel on a prop.
		Engine::GelKind FindCoat(Engine::BodyHandle body) const;

		const char* StepSound() const;

		// PortalSceneEffects.cpp.
		void BuildCaster();

		// Once their models are read.
		void FillCaster();

		void FillShots();

		void BuildEffects();

		void BuildRims();

		// Fires a burst again, in the rift's colours.
		void SetOff(entt::entity emitter, std::size_t rift, float brightness, const glm::vec3& position, const glm::quat& rotation,
			const glm::vec3& scale);

		glm::vec3 CasterTip(std::size_t rift) const;

		Aim GetAim() const;

		void Fire(std::uint32_t rift);

		void Land(Shot& shot);

		void UpdateShots(float dt);

		void UpdateRims();

		void UpdateEnergy(float dt);

		void UpdateCaster(float dt);

		// The outline of what can be picked up or used, and the beam to what is held.
		void UpdateHold(float dt);

		glm::quat ViewFeedback() const;

		void HandleMovementFeedback(const Engine::PortalCharacter::Events& events);

		Engine::SceneLook look;
		Engine::PauseMenu pause;
		Loops loops;
		Engine::EventSubscription collisions;
		std::vector<const char*> stepSounds; // By PortalSystem surface.
		std::array<std::uint32_t, PartKindCount> partMaterials{};
		Engine::PortalCharacter::Input input;
		Engine::PrimitiveFigure figure;
		entt::entity body = entt::null;
		entt::entity bodyCopy = entt::null;

		// Alternating rifts, so each has its own colour of core.
		std::array<Shot, 6> shots;
		std::array<Impact, 4> impacts;
		std::array<Rim, RiftCount> rims;
		std::size_t nextShot = 0;
		std::size_t nextImpact = 0;
		std::vector<Remains> remains;
		std::array<entt::entity, 3> ashes{ entt::null, entt::null, entt::null };
		std::size_t nextAshes = 0;
		struct SplashEffect
		{
			entt::entity Drops = entt::null;
			entt::entity Ring = entt::null;
		};
		std::array<SplashEffect, 3> splashes;
		std::size_t nextSplash = 0;
		entt::entity dust = entt::null;
		entt::entity muzzle = entt::null;
		entt::entity muzzleLight = entt::null;
		std::uint32_t muzzleRift = 0;
		std::uint32_t emitterSeed = 0;

		// The caster three times: the first-person one, the one in the figure's hands, and
		// that one's copy past a rift. Only the first shows in the main view.
		entt::entity caster = entt::null;
		entt::entity heldCaster = entt::null;
		entt::entity heldCasterCopy = entt::null;

		// How the caster and the view move.
		Engine::Spring casterMove;
		Engine::Spring casterTurn;
		Engine::Spring viewKick;
		glm::vec2 lookLag{ 0.0f };
		float recoilShake = 0.0f;
		float muzzleGlow = 0.0f;
		float bobPhase = 0.0f;
		float bobAmount = 0.0f;
		float walked = 0.0f;
		float strafe = 0.0f;
		float surge = 0.0f;
		float lift = 0.0f;
		float fovBoost = 0.0f;
		float rush = 0.0f;		   // Of air.
		std::size_t flingStep = 0; // Phrases played since the last landing,
		float flingTime = -10.0f;  // and when the last one was.

		// Outlives visits: the GPU may still be using it when the scene exits.
		std::shared_ptr<Engine::Outline> outline;
		std::uint32_t outlineHandle = 0;
		entt::entity outlined = entt::null;
		bool outlineHeld = false;
		entt::entity beam = entt::null;
		entt::entity catchBurst = entt::null;
		entt::entity wasHeld = entt::null;
		bool canUse = false;

		bool captured = false;
		std::unique_ptr<Engine::UiPage> hud;


		std::array<bool, RiftCount> sightFits{ false, false };
		std::array<bool, RiftCount> sightOpen{ false, false };
		float sightAt = 0.0f; // When to look again.

	};

} // namespace Portals
