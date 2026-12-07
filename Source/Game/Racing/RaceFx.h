#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace Engine
{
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

		// Metal on metal or tarmac: a fan of hot streaks.
		void Sparks(const glm::vec3& position, const glm::vec3& direction, float amount);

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

		std::unique_ptr<Engine::VfxDirector> director;
		std::shared_ptr<Engine::PyroVolumes> pyro;
		float smokeBudget = 0.0f;
		float flameBudget = 0.0f;
		float sprayBudget = 0.0f;
		std::uint32_t seed = 1;
	};

} // namespace Game::Racing
