#include "Game/Racing/RaceFx.h"

#include "Engine/Systems/Renderer/Features/PyroVolumes.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Renderer/Vfx/VfxDirector.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace Game::Racing
{

	namespace
	{

		Engine::VfxDirector::Float3 F3(const glm::vec3& v)
		{
			return { v.x, v.y, v.z };
		}

	} // namespace

	RaceFx::RaceFx() = default;

	RaceFx::~RaceFx() = default;

	void RaceFx::Start(Engine::Scene& scene)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		// Kept across visits: the GPU may still be using it when the scene exits.
		if (!pyro)
		{
			pyro = std::make_shared<Engine::PyroVolumes>();
		}

		render->Renderer->AddFeature(pyro);
		settings = render->Settings;
		bursts.clear();
		Engine::VfxDirector::Targets targets;
		targets.Particles = &render->Renderer->GetParticles();
		targets.Lights = &render->Renderer->GetLights();
		targets.Pyro = pyro;
		director = std::make_unique<Engine::VfxDirector>(std::move(targets));
	}

	void RaceFx::Stop(Engine::Scene& scene)
	{
		director.reset();

		if (settings)
		{
			settings->Fx.Sparks.clear();
		}

		settings = nullptr;
		bursts.clear();

		if (auto* render = scene.GetRenderServices(); render && render->Renderer && pyro)
		{
			render->Renderer->RemoveFeature(pyro.get());
		}
	}

	void RaceFx::Update(float dt, const glm::vec3& camera)
	{
		if (director)
		{
			director->Update(dt, F3(camera));
		}

		// Screen-space showers: age them, carry them along with the cars, and hand them to the
		// screen effects pass (it projects each from its world point every frame).
		if (settings)
		{
			auto& list = settings->Fx.Sparks;
			list.clear();

			for (auto& burst : bursts)
			{
				burst.Age += dt;
				burst.Position += burst.Carry * dt;
			}

			bursts.erase(std::remove_if(bursts.begin(), bursts.end(), [](const ScreenBurst& b) { return b.Age >= b.Lifetime; }), bursts.end());

			for (const auto& burst : bursts)
			{
				Engine::RenderSettings::ScreenSparkBurst spark;
				spark.World = std::array<float, 3>{ burst.Position.x, burst.Position.y, burst.Position.z };
				spark.Age = burst.Age;
				spark.Lifetime = burst.Lifetime;
				spark.Count = static_cast<std::uint32_t>(std::clamp(14.0f + 26.0f * burst.Amount, 12.0f, 48.0f));
				spark.Speed = 0.55f + 0.35f * std::min(burst.Amount, 1.5f);
				spark.Gravity = 1.6f;
				spark.Direction = 90.0f;
				spark.Spread = 200.0f;
				spark.Width = 2.2f + 1.2f * std::min(burst.Amount, 1.5f);
				spark.Strength = 1.6f;
				spark.ColorStart = { 1.0f, 0.92f, 0.65f };
				spark.ColorEnd = { 1.0f, 0.35f, 0.05f };
				spark.Seed = burst.Seed;
				list.push_back(spark);
			}
		}
	}

	void RaceFx::Burst(const glm::vec3& position, const glm::vec3& carry, float amount)
	{
		if (!settings || amount <= 0.01f)
		{
			return;
		}

		if (bursts.size() >= 3) // Every screen pixel tests every streak: keep the list short.
		{
			bursts.erase(bursts.begin()); // The oldest gives way.
		}

		ScreenBurst burst;
		burst.Position = position;
		burst.Carry = carry * 0.9f;
		burst.Amount = amount;
		burst.Lifetime = 0.35f + 0.25f * std::min(amount, 1.5f);
		burst.Seed = seed++;
		bursts.push_back(burst);
	}

	float RaceFx::Shake() const
	{
		return director ? director->GetCameraShake() : 0.0f;
	}

	void RaceFx::Sparks(const glm::vec3& position, const glm::vec3& direction, float amount, const glm::vec3& carry)
	{
		if (!director || amount <= 0.01f)
		{
			return;
		}

		Engine::SimpleParticle spark;
		spark.Hint = Engine::ParticleHint::Spark;
		spark.Color = { 1.0f, 0.62f, 0.22f, 1.0f };
		// Big, hot, showy showers (arcade sparks read from the chase cam, not as a fizz).
		spark.Size = 0.09f;
		const glm::vec3 v = direction * 12.0f + glm::vec3(0.0f, 4.0f, 0.0f) + carry * 0.85f;
		spark.Velocity = { v.x, v.y, v.z };
		spark.Spread = 1.1f;
		spark.SpeedVariance = 0.7f;
		spark.Lifetime = 0.55f;
		spark.LifetimeVariance = 0.6f;
		spark.Gravity = { 0.0f, -16.0f, 0.0f };
		spark.Count = static_cast<std::uint32_t>(16.0f + 110.0f * std::min(amount, 1.5f));
		spark.Emissive = 4.0f; // The stronger glow of the console look bloomed hotter ones into blobs.
		spark.Seed = seed++;
		director->SpawnParticles(spark, F3(position));
	}

	void RaceFx::GlassShard(const glm::vec3& position, const glm::vec3& velocity, float size, std::uint32_t count)
	{
		if (!director)
		{
			return;
		}

		Engine::SimpleParticle glass;
		glass.Hint = Engine::ParticleHint::Magic;
		glass.Color = { 0.7f, 0.82f, 0.86f, 0.9f };
		glass.Size = size;
		glass.SizeVariance = 0.5f;
		glass.Velocity = { velocity.x, velocity.y, velocity.z };
		glass.Spread = 0.7f;
		glass.SpeedVariance = 0.5f;
		glass.Area = { 0.08f, 0.08f, 0.08f };
		glass.Lifetime = 1.1f;
		glass.LifetimeVariance = 0.4f;
		glass.Gravity = { 0.0f, -13.0f, 0.0f };
		glass.Count = count;
		glass.Emissive = 0.5f;
		glass.Seed = seed++;
		director->SpawnParticles(glass, F3(position));
	}

	void RaceFx::Crash(const glm::vec3& position, const glm::vec3& velocity, float strength, bool fire)
	{
		if (!director)
		{
			return;
		}

		// Glass: glittering bits.
		Engine::SimpleParticle glass;
		glass.Hint = Engine::ParticleHint::Magic;
		glass.Color = { 0.75f, 0.85f, 0.9f, 0.9f };
		glass.Size = 0.04f;
		const glm::vec3 v = velocity * 0.6f + glm::vec3(0.0f, 3.5f, 0.0f);
		glass.Velocity = { v.x, v.y, v.z };
		glass.Spread = 1.4f;
		glass.SpeedVariance = 0.7f;
		glass.Lifetime = 0.9f;
		glass.Gravity = { 0.0f, -11.0f, 0.0f };
		glass.Count = static_cast<std::uint32_t>(40.0f + 80.0f * strength);
		glass.Emissive = 0.6f;
		glass.Seed = seed++;
		director->SpawnParticles(glass, F3(position + glm::vec3(0.0f, 0.6f, 0.0f)));

		// Dirty bits of trim and plastic.
		Engine::SimpleParticle bits;
		bits.Hint = Engine::ParticleHint::Dust;
		bits.Color = { 0.08f, 0.08f, 0.08f, 1.0f };
		bits.Size = 0.12f;
		bits.Velocity = glass.Velocity;
		bits.Spread = 1.2f;
		bits.Lifetime = 1.4f;
		bits.Gravity = { 0.0f, -12.0f, 0.0f };
		bits.Count = static_cast<std::uint32_t>(20.0f + 30.0f * strength);
		bits.Seed = seed++;
		director->SpawnParticles(bits, F3(position));

		Sparks(position, glm::length(velocity) > 0.1f ? glm::normalize(velocity) : glm::vec3(0, 1, 0), 1.0f);

		// Grey-brown smoke rolling off.
		Engine::SimpleParticle smoke;
		smoke.Hint = Engine::ParticleHint::Smoke;
		smoke.Color = { 0.22f, 0.21f, 0.2f, 0.6f };
		smoke.Size = 1.4f;
		smoke.Velocity = { velocity.x * 0.2f, 1.6f, velocity.z * 0.2f };
		smoke.Spread = 0.8f;
		smoke.Area = { 1.0f, 0.4f, 1.6f };
		smoke.Lifetime = 2.4f;
		smoke.Rate = 30.0f;
		smoke.Duration = 0.6f;
		smoke.Drag = 0.6f;
		smoke.Seed = seed++;
		director->SpawnParticles(smoke, F3(position));

		if (fire)
		{
			using Style = Engine::VfxDirector::ExplosionStyle;
			Engine::VfxDirector::ExplosionDesc explosion;
			explosion.Position = F3(position + glm::vec3(0.0f, 0.5f, 0.0f));
			explosion.Size = 3.0f + 2.0f * strength;
			explosion.Intensity = 0.8f + 0.6f * strength;
			explosion.GroundHeight = position.y - 0.7f;
			explosion.Style = Style::Fiery;
			director->SpawnExplosion(explosion);
		}
	}

	void RaceFx::TyreSmoke(const glm::vec3& position, const glm::vec3& velocity, float amount, float dt)
	{
		if (!director || amount <= 0.01f)
		{
			return;
		}

		smokeBudget += dt * 26.0f * amount;

		if (smokeBudget < 1.0f)
		{
			return;
		}

		Engine::SimpleParticle smoke;
		smoke.Hint = Engine::ParticleHint::Smoke;
		smoke.Color = { 0.75f, 0.74f, 0.72f, 0.35f };
		smoke.Size = 1.1f;
		smoke.SizeVariance = 0.4f;
		smoke.Velocity = { velocity.x * 0.15f, 0.7f, velocity.z * 0.15f };
		smoke.Spread = 0.7f;
		smoke.Area = { 0.4f, 0.05f, 0.4f };
		smoke.Lifetime = 1.6f;
		smoke.Drag = 1.2f;
		smoke.Count = static_cast<std::uint32_t>(smokeBudget);
		smoke.Seed = seed++;
		smokeBudget -= static_cast<float>(smoke.Count);
		director->SpawnParticles(smoke, F3(position));
	}

	void RaceFx::BoostFlame(const glm::vec3& position, const glm::vec3& backward, float dt)
	{
		if (!director)
		{
			return;
		}

		flameBudget += dt * 90.0f;

		if (flameBudget < 1.0f)
		{
			return;
		}

		Engine::SimpleParticle flame;
		flame.Hint = Engine::ParticleHint::Flame;
		flame.Color = { 0.35f, 0.55f, 1.0f, 1.0f };
		flame.Size = 0.28f;
		const glm::vec3 v = backward * 9.0f;
		flame.Velocity = { v.x, v.y, v.z };
		flame.Spread = 0.15f;
		flame.Lifetime = 0.12f;
		flame.Count = static_cast<std::uint32_t>(flameBudget);
		flame.Emissive = 3.5f;
		flame.Seed = seed++;
		flameBudget -= static_cast<float>(flame.Count);
		director->SpawnParticles(flame, F3(position));
	}

	void RaceFx::Spray(const glm::vec3& position, const glm::vec3& velocity, float amount, float dt)
	{
		if (!director || amount <= 0.01f)
		{
			return;
		}

		sprayBudget += dt * 40.0f * amount;

		if (sprayBudget < 1.0f)
		{
			return;
		}

		Engine::SimpleParticle spray;
		spray.Hint = Engine::ParticleHint::Generic;
		spray.Color = { 0.6f, 0.63f, 0.66f, 0.25f };
		spray.Size = 0.9f;
		spray.Velocity = { velocity.x * 0.3f, 1.2f, velocity.z * 0.3f };
		spray.Spread = 0.6f;
		spray.Area = { 0.8f, 0.1f, 0.3f };
		spray.Lifetime = 0.7f;
		spray.Drag = 2.0f;
		spray.Gravity = { 0.0f, -2.0f, 0.0f };
		spray.Count = static_cast<std::uint32_t>(sprayBudget);
		spray.Seed = seed++;
		sprayBudget -= static_cast<float>(spray.Count);
		director->SpawnParticles(spray, F3(position));
	}

	void RaceFx::Firework(const glm::vec3& position, const glm::vec3& color)
	{
		if (!director)
		{
			return;
		}

		Engine::SimpleParticle burst;
		burst.Hint = Engine::ParticleHint::Spark;
		burst.Color = { color.r, color.g, color.b, 1.0f };
		burst.Size = 0.12f;
		burst.Velocity = { 0.0f, 0.0f, 0.0f };
		burst.Spread = 3.14159f;
		burst.SpeedVariance = 0.25f;
		burst.Velocity = { 0.0f, 9.0f, 0.0f };
		burst.Lifetime = 1.4f;
		burst.LifetimeVariance = 0.3f;
		burst.Gravity = { 0.0f, -4.0f, 0.0f };
		burst.Drag = 0.8f;
		burst.Count = 220;
		burst.Emissive = 4.0f;
		burst.Seed = seed++;
		director->SpawnParticles(burst, F3(position));
		Engine::SimpleParticle glitter = burst;
		glitter.Hint = Engine::ParticleHint::Magic;
		glitter.Color = { 1.0f, 0.95f, 0.8f, 1.0f };
		glitter.Size = 0.06f;
		glitter.Count = 120;
		glitter.Lifetime = 2.0f;
		glitter.Seed = seed++;
		director->SpawnParticles(glitter, F3(position));
	}

} // namespace Game::Racing
