#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace Engine
{
	struct RenderSettings;
	class Scene;
	class VfxDirector;
	class PyroVolumes;
} // namespace Engine

// Particles for the show: sparks off metal, tyre smoke, boost flames, crash bursts (glass,
// debris, smoke, sometimes fire), and fireworks for the podium. A thin layer over the
// engine's VfxDirector; everything is a no-op without a renderer.
namespace Game::Racing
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

		// Exhaust flame while boosting (call each frame).
		void BoostFlame(const glm::vec3& position, const glm::vec3& backward, float dt);

		// Water thrown up by the wheels on wet roads.
		void Spray(const glm::vec3& position, const glm::vec3& velocity, float amount, float dt);

		void Firework(const glm::vec3& position, const glm::vec3& color);

		// Camera shake (0..1) from explosions.
		float Shake() const;

	  private:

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
		float smokeBudget = 0.0f;
		float flameBudget = 0.0f;
		float sprayBudget = 0.0f;
		std::uint32_t seed = 1;
	};

} // namespace Game::Racing
