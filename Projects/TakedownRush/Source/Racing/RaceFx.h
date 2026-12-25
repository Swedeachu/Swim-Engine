#pragma once

#include "Engine/Components/MeshRenderer.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace Engine
{
	struct RenderSettings;
	class Scene;
	class VfxDirector;
	class PyroVolumes;
	class AirWarps;
} // namespace Engine

// Particles for the show: sparks off metal, tyre smoke, boost flames, crash bursts (glass,
// debris, smoke, sometimes fire), and fireworks for the podium. A thin layer over the
// engine's VfxDirector; everything is a no-op without a renderer.
namespace TakedownRush
{

	class RaceFx
	{

	  public:

		RaceFx();
		~RaceFx();
		RaceFx(const RaceFx&) = delete;
		RaceFx& operator=(const RaceFx&) = delete;

		void Start(Engine::Scene& scene);

		void Stop(Engine::Scene& scene);

		void Update(float dt, const glm::vec3& camera);

		// Metal on metal or tarmac: a fan of hot streaks. `carry`: the velocity of what struck,
		// so the shower travels with the cars instead of being left behind at 200 km/h.
		void Sparks(const glm::vec3& position, const glm::vec3& direction, float amount, const glm::vec3& carry = glm::vec3(0.0f));

		// A big screen-space shower of streaks over a hit (shunts, takedowns, heavy knocks),
		// riding along at `carry`; drawn by the screen effects pass for about half a second.
		void Burst(const glm::vec3& position, const glm::vec3& carry, float amount);

		// A car wrecking: glass, bits, smoke; `fire` for the big ones.
		void Crash(const glm::vec3& position, const glm::vec3& velocity, float strength, bool fire);

		// Shards off a broken window: each a small glittering burst moving at `velocity`.
		void GlassShard(const glm::vec3& position, const glm::vec3& velocity, float size, std::uint32_t count = 3);

		// Tyre smoke where the wheels slide (call each frame while sliding).
		void TyreSmoke(const glm::vec3& position, const glm::vec3& velocity, float amount, float dt);

		// Boost: blue flame out of a car's own exhaust pipes, with a bright star at each mouth and
		// its light on the road. Call every frame for every car near the camera with the body's
		// shown place; `boosting` lights and puts it out (it catches and dies over a moment).
		void BoostFlame(Engine::Scene& scene, int car, const std::vector<glm::vec3>& pipes, const glm::vec3& position, const glm::quat& rotation, bool boosting,
			const glm::vec3& camera, float dt);

		// Fire standing at a place this frame (`height` and `radius` in metres), and the smoke of
		// burning tyres and oil over it. Call before Update, every frame it burns.
		void Flame(const glm::vec3& base, float height, float radius, float seed, float strength = 1.0f);
		void BlackSmoke(const glm::vec3& base, float height, float radius, float amount, float seed);

		// What something on fire leaves behind it as it flies. `owed` keeps count between frames.
		void FlameTrail(const glm::vec3& position, const glm::vec3& velocity, float amount, float& owed, float dt);

		// The sparks and flying bits of a tank going up (the fire itself: Flame).
		void Fireball(const glm::vec3& position, const glm::vec3& velocity);

		// Air that shimmers with heat at a place, this frame (call before Update; the nearest ones show).
		void Heat(const glm::vec3& position, float radius, float amount);

		// Water thrown up by the wheels on wet roads.
		void Spray(const glm::vec3& position, const glm::vec3& velocity, float amount, float dt);

		// What a stunt's show throws up (CourseData.h).
		void Show(const struct SceneryBurst& burst);

		void Firework(const glm::vec3& position, const glm::vec3& color);

		// Camera shake (0..1) from explosions.
		float Shake() const;

	  private:

		struct Jet
		{
			int Car = -1;
			float Power = 0.0f; // 0 out, 1 burning, over 1 as it catches.
			float Kick = 0.0f;
			bool Seen = false;
			std::array<entt::entity, 4> Jets{ entt::null, entt::null, entt::null, entt::null };
			std::array<entt::entity, 4> Stars{ entt::null, entt::null, entt::null, entt::null };
			entt::entity Light = entt::null;
		};

		void HideFlame(Engine::Scene& scene, Jet& flame);

		std::array<Jet, 6> flames;
		std::array<std::vector<Engine::MeshRendererPart>, 3> jets; // The pictures of a jet, in turn.
		float flameClock = 0.0f;

		struct ScreenBurst
		{
			glm::vec3 Position{ 0.0f };
			glm::vec3 Carry{ 0.0f };
			float Age = 0.0f;
			float Lifetime = 0.5f;
			float Amount = 1.0f;
			std::uint32_t Seed = 1;
		};

		std::unique_ptr<Engine::VfxDirector> director;
		Engine::RenderSettings* settings = nullptr;
		std::vector<ScreenBurst> bursts;
		std::shared_ptr<Engine::PyroVolumes> pyro;
		std::shared_ptr<Engine::AirWarps> air;
		struct Standing;
		std::vector<Standing> standing; // Fires and smoke of this frame.
		std::vector<glm::vec4> heat; // w: radius...
		std::vector<float> heatAmount;
		float smokeBudget = 0.0f;
		float sprayBudget = 0.0f;
		std::uint32_t seed = 1;
	};

} // namespace TakedownRush
