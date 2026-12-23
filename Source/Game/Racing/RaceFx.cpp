#include "Game/Racing/RaceFx.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Features/AirWarps.h"
#include "Engine/Systems/Renderer/Features/PyroVolumes.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Renderer/Vfx/VfxDirector.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RacingContent.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/SceneryProps.h"
#include "Game/Racing/UvMesh.h"

#include <algorithm>
#include <numeric>
#include <cmath>
#include <span>
#include <string>

namespace Game::Racing
{

	namespace
	{

		Engine::VfxDirector::Float3 F3(const glm::vec3& v)
		{
			return { v.x, v.y, v.z };
		}

		float Wobble(float x)
		{
			const float i = std::floor(x);
			const float f = x - i;
			const auto h = [](float v) { return glm::fract(std::sin(v * 127.1f) * 43758.5453f); };
			return glm::mix(h(i), h(i + 1.0f), f * f * (3.0f - 2.0f * f));
		}

		// The jet side on, mouth at u = 0: a white-blue core with shock diamonds inside a blue
		// sheath that frays toward the tip.
		TextureImage MakeJetTexture(int variant)
		{
			TextureImage image(256, 96);
			const float seed = static_cast<float>(variant) * 37.3f;

			for (int y = 0; y < image.Height; ++y)
			{
				for (int x = 0; x < image.Width; ++x)
				{
					const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(image.Width);
					const float v = ((static_cast<float>(y) + 0.5f) / static_cast<float>(image.Height) - 0.5f) * 2.0f;
					const float lick = 0.16f * (Wobble(u * 7.0f + seed + (v > 0.0f ? 50.0f : 0.0f)) - 0.5f) * u;
					const float width = 0.62f * std::pow(std::max(1.0f - u, 0.0f), 0.55f) * (0.62f + 0.75f * std::min(u * 5.0f, 1.0f) * (1.0f - 0.35f * u)) + lick;
					const float d = std::abs(v) / std::max(width, 0.02f);
					const float sheath = std::pow(std::clamp(1.0f - d, 0.0f, 1.0f), 0.8f) * glm::smoothstep(1.0f, 0.55f, u);
					const float streak = 0.75f + 0.5f * Wobble(v * 9.0f + seed + u * 2.0f);
					const float diamonds = 0.65f + 0.35f * std::cos(u * 34.0f + static_cast<float>(variant));
					const float core = std::pow(std::clamp(1.0f - d * 2.1f, 0.0f, 1.0f), 1.2f) * glm::smoothstep(0.62f, 0.05f, u) * diamonds;
					const glm::vec3 blue = glm::mix(glm::vec3(0.16f, 0.42f, 1.0f), glm::vec3(0.2f, 0.16f, 0.95f), u);
					const glm::vec3 color = glm::mix(blue, glm::vec3(0.86f, 0.95f, 1.0f), std::clamp(core * 1.3f, 0.0f, 1.0f));
					image.Set(x, y, color, std::clamp(sheath * streak * 0.55f + core * 0.8f, 0.0f, 1.0f));
				}
			}

			return image;
		}

		// The mouth seen from behind: a hot point, a blue halo and thin star rays.
		TextureImage MakeStarTexture()
		{
			TextureImage image(128, 128);

			for (int y = 0; y < 128; ++y)
			{
				for (int x = 0; x < 128; ++x)
				{
					const glm::vec2 p((static_cast<float>(x) - 63.5f) / 63.5f, (static_cast<float>(y) - 63.5f) / 63.5f);
					const float r = glm::length(p);
					const float edge = glm::smoothstep(1.0f, 0.6f, r);
					const float halo = std::exp(-r * r * 11.0f) * 0.75f + std::exp(-r * 4.2f) * 0.22f;
					const float hot = std::exp(-r * r * 90.0f);
					const float ray = std::exp(-std::abs(p.y) * 55.0f) * std::exp(-std::abs(p.x) * 3.2f) * 0.6f + std::exp(-std::abs(p.x) * 70.0f) * std::exp(-std::abs(p.y) * 5.5f) * 0.3f;
					const float white = std::clamp(hot * 1.4f + ray * 0.35f, 0.0f, 1.0f);
					image.Set(x, y, glm::mix(glm::vec3(0.18f, 0.42f, 1.0f), glm::vec3(0.92f, 0.97f, 1.0f), white), std::clamp((halo + hot + ray) * edge, 0.0f, 1.0f));
				}
			}

			return image;
		}

		std::uint32_t GlowMaterial(Engine::RenderServices& render, const std::string& name, const TextureImage& image, float strength)
		{
			Engine::MaterialDesc desc;
			desc.Name = name;
			desc.Blend = Engine::MaterialBlend::Transparent;
			desc.Unlit = true;
			desc.DoubleSided = true;
			desc.BaseColorTexture = render.Meshes->RegisterTexture(name + "/glow", static_cast<std::uint32_t>(image.Width), static_cast<std::uint32_t>(image.Height),
				std::span<const std::uint8_t>(image.Pixels), true, true);
			desc.EmissiveTexture = desc.BaseColorTexture;
			desc.Emissive = { strength, strength, strength };
			const std::uint32_t existing = render.Materials->FindByName(name);

			if (existing != render.Materials->GetDefault() && render.Materials->Find(existing))
			{
				render.Materials->Update(existing, desc);
				return existing;
			}

			return render.Materials->Create(desc);
		}

	} // namespace

	struct RaceFx::Standing
	{
		Engine::PyroVolumes::Volume Volume;
	};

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

		if (!air)
		{
			air = std::make_shared<Engine::AirWarps>();
		}

		render->Renderer->AddFeature(air);
		settings = render->Settings;
		bursts.clear();
		Engine::VfxDirector::Targets targets;
		targets.Particles = &render->Renderer->GetParticles();
		targets.Lights = &render->Renderer->GetLights();
		targets.Pyro = pyro;
		director = std::make_unique<Engine::VfxDirector>(std::move(targets));

		// The boost flames' cards: one pool, handed to whichever cars are boosting.
		for (int k = 0; k < 3; ++k)
		{
			jetMaterials[static_cast<std::size_t>(k)] = GlowMaterial(*render, "Racing/Flame/jet" + std::to_string(k), MakeJetTexture(k), 9.0f);
		}

		starMaterial = GlowMaterial(*render, "Racing/Flame/star", MakeStarTexture(), 11.0f);
		auto card = render->Meshes->Find("Racing/Flame/card");

		if (!card)
		{
			// Along +X from its left edge, facing +Z.
			UvMesh mesh;
			mesh.Quad({ 0.0f, -0.5f, 0.0f }, { 1.0f, -0.5f, 0.0f }, { 1.0f, 0.5f, 0.0f }, { 0.0f, 0.5f, 0.0f }, { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 });
			card = render->Meshes->Register("Racing/Flame/card", mesh.ToMeshData());
		}

		const auto glow = [&](std::uint32_t material)
		{
			const entt::entity entity = scene.CreateEntity("Boost flame");
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(glm::vec3(0.0f, -500.0f, 0.0f), glm::vec3(0.001f)));
			Engine::MeshRenderer renderer;
			renderer.Parts = { { card, material } };
			renderer.Flags = Swim::Render::RenderObjectFlags::None;
			scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
			return entity;
		};

		for (Jet& flame : flames)
		{
			flame = {};

			for (std::size_t k = 0; k < flame.Jets.size(); ++k)
			{
				flame.Jets[k] = glow(jetMaterials[k % 3]);
				flame.Stars[k] = glow(starMaterial);
			}

			flame.Light = scene.CreateEntity("Boost light");
			scene.AddComponent<Engine::Transform>(flame.Light, Engine::Transform());
			Engine::Light light;
			light.Kind = Engine::LightKind::Point;
			light.Color = { 0.3f, 0.52f, 1.0f };
			light.Range = 9.0f;
			light.Enabled = false;
			scene.AddComponent<Engine::Light>(flame.Light, light);
		}
	}

	void RaceFx::Stop(Engine::Scene& scene)
	{
		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer() && air)
		{
			air->Warps.clear();
			render->Renderer->RemoveFeature(air.get());
		}

		director.reset();

		for (Jet& flame : flames)
		{
			auto& registry = scene.GetRegistry();

			for (std::size_t k = 0; k < flame.Jets.size(); ++k)
			{
				for (const entt::entity entity : { flame.Jets[k], flame.Stars[k] })
				{
					if (registry.valid(entity))
					{
						scene.DestroyEntity(entity);
					}
				}
			}

			if (registry.valid(flame.Light))
			{
				scene.DestroyEntity(flame.Light);
			}

			flame = {};
		}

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

	void RaceFx::Heat(const glm::vec3& position, float radius, float amount)
	{
		if (director && amount > 0.02f)
		{
			heat.push_back({ position, radius });
			heatAmount.push_back(amount);
		}
	}

	void RaceFx::Update(float dt, const glm::vec3& camera)
	{
		if (air)
		{
			// Farthest first, as they are drawn; the nearest are kept.
			std::vector<std::size_t> order(heat.size());
			std::iota(order.begin(), order.end(), std::size_t{ 0 });
			const auto away = [&](std::size_t i) { return glm::distance(glm::vec3(heat[i]), camera); };
			std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return away(a) > away(b); });
			const std::size_t skip = order.size() > Engine::AirWarps::MaxWarps ? order.size() - Engine::AirWarps::MaxWarps : 0;
			air->Warps.clear();
			air->Time += dt;

			for (std::size_t k = skip; k < order.size(); ++k)
			{
				const glm::vec4& h = heat[order[k]];
				air->Warps.push_back({ { h.x, h.y, h.z }, h.w, heatAmount[order[k]], 0.0f, 1.0f });
			}

			heat.clear();
			heatAmount.clear();
		}

		if (director)
		{
			director->Update(dt, F3(camera));

			// The director lists its own anew each time; what stands and burns comes after.
			for (const Standing& fire : standing)
			{
				if (pyro->Volumes.size() < Engine::PyroVolumes::MaxVolumes)
				{
					pyro->Volumes.push_back(fire.Volume);
				}
			}
		}

		standing.clear();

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
				spark.Count = static_cast<std::uint32_t>(std::clamp(26.0f + 22.0f * burst.Amount, 24.0f, 48.0f));
				spark.Speed = 0.8f + 0.35f * std::min(burst.Amount, 1.5f);
				spark.Gravity = 1.6f;
				spark.Direction = 90.0f;
				spark.Spread = 200.0f;
				spark.Width = 1.3f + 0.5f * std::min(burst.Amount, 1.5f);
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
			explosion.Size = 2.4f + 1.4f * strength;
			explosion.Intensity = 0.35f + 0.3f * strength;
			explosion.GroundHeight = position.y - 0.7f;
			explosion.Style = Style::Fiery;
			director->SpawnExplosion(explosion);
		}
	}

	void RaceFx::Flame(const glm::vec3& base, float height, float radius, float seedValue, float strength)
	{
		if (director && height > 0.05f)
		{
			Engine::PyroVolumes::Volume volume;
			volume.Kind = Engine::PyroVolumes::Type::Blaze;
			volume.Position = F3(base);
			volume.Height = height;
			volume.Radius = radius;
			volume.Seed = seedValue;
			volume.Intensity = strength;
			volume.Density = 2.2f;
			volume.RiseSpeed = 3.6f;
			standing.push_back({ volume });
		}
	}

	void RaceFx::BlackSmoke(const glm::vec3& base, float height, float radius, float amount, float seedValue)
	{
		if (director && amount > 0.02f)
		{
			Engine::PyroVolumes::Volume volume;
			volume.Kind = Engine::PyroVolumes::Type::Billow;
			volume.Position = F3(base);
			volume.Height = height;
			volume.Radius = radius;
			volume.Density = 1.3f * amount;
			volume.RiseSpeed = 2.6f;
			volume.Seed = seedValue;
			volume.SmokeAlbedo = 0.018f;
			volume.SmokeGlowStrength = 0.35f * amount;
			standing.push_back({ volume });
		}
	}

	void RaceFx::FlameTrail(const glm::vec3& position, const glm::vec3& velocity, float amount, float& owed, float dt)
	{
		const float speed = glm::length(velocity);
		owed += dt * std::min(speed, 45.0f) * 2.2f * amount;

		if (!director || owed < 1.0f)
		{
			return;
		}

		// Burning drops, and the smoke they draw.
		Engine::SimpleParticle fire;
		fire.Hint = Engine::ParticleHint::Spark;
		fire.Color = { 1.0f, 0.42f, 0.1f, 1.0f };
		fire.Size = 0.1f;
		fire.SizeVariance = 0.5f;
		fire.Velocity = { velocity.x * 0.35f, velocity.y * 0.35f + 1.8f, velocity.z * 0.35f };
		fire.Spread = 0.5f;
		fire.Area = { 0.7f, 0.4f, 0.9f };
		fire.Lifetime = 0.55f;
		fire.LifetimeVariance = 0.5f;
		fire.Drag = 1.2f;
		fire.Gravity = { 0.0f, -6.0f, 0.0f };
		fire.Count = static_cast<std::uint32_t>(owed);
		fire.Emissive = 3.0f;
		fire.Seed = seed++;
		director->SpawnParticles(fire, F3(position));
		Engine::SimpleParticle smoke = fire;
		smoke.Hint = Engine::ParticleHint::Smoke;
		smoke.Color = { 0.035f, 0.032f, 0.03f, 0.75f };
		smoke.Gravity = { 0.0f, 0.6f, 0.0f };
		smoke.Size = 1.7f;
		smoke.Lifetime = 2.2f;
		smoke.Emissive = 0.0f;
		smoke.Count = std::max(1u, fire.Count / 2u);
		smoke.Seed = seed++;
		director->SpawnParticles(smoke, F3(position + glm::vec3(0.0f, 0.7f, 0.0f)));
		owed -= static_cast<float>(fire.Count);
	}

	void RaceFx::Fireball(const glm::vec3& position, const glm::vec3& velocity)
	{
		Sparks(position + glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f, 0.9f, 0.0f), 1.3f, velocity);
		Burst(position, velocity, 1.2f);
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

	void RaceFx::HideFlame(Engine::Scene& scene, Jet& flame)
	{
		auto& registry = scene.GetRegistry();

		for (std::size_t k = 0; k < flame.Jets.size(); ++k)
		{
			for (const entt::entity entity : { flame.Jets[k], flame.Stars[k] })
			{
				if (registry.valid(entity))
				{
					registry.patch<Engine::MeshRenderer>(entity, [](Engine::MeshRenderer& renderer) { renderer.Flags = Swim::Render::RenderObjectFlags::None; });
				}
			}
		}

		if (registry.valid(flame.Light))
		{
			registry.patch<Engine::Light>(flame.Light, [](Engine::Light& light) { light.Enabled = false; });
		}

		flame.Car = -1;
		flame.Power = 0.0f;
		flame.Kick = 0.0f;
	}

	void RaceFx::BoostFlame(Engine::Scene& scene, int car, const std::vector<glm::vec3>& pipes, const glm::vec3& position, const glm::quat& rotation, bool boosting,
		const glm::vec3& camera, float dt)
	{
		if (!director || pipes.empty())
		{
			return;
		}

		Jet* flame = nullptr;

		for (Jet& f : flames)
		{
			if (f.Car == car)
			{
				flame = &f;
				break;
			}

			if (f.Car < 0 && !flame)
			{
				flame = &f;
			}
		}

		if (!flame || (flame->Car != car && !boosting))
		{
			return;
		}

		if (flame->Car != car)
		{
			flame->Car = car;
			flame->Power = 0.0f;
			flame->Kick = 1.0f; // It lights with a bang.
		}

		flame->Power += (boosting ? 1.0f - flame->Power : -flame->Power) * (1.0f - std::exp(-dt * (boosting ? 26.0f : 14.0f)));
		flame->Kick *= std::exp(-dt * 7.0f);

		if (!boosting && flame->Power < 0.04f)
		{
			HideFlame(scene, *flame);
			return;
		}

		flameClock += dt;
		auto& registry = scene.GetRegistry();
		const glm::vec3 back = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
		const float power = flame->Power * (1.0f + 0.7f * flame->Kick);
		glm::vec3 middle(0.0f);
		const auto show = [&](entt::entity entity, const glm::vec3& at, const glm::mat3& basis, const glm::vec3& scale, std::uint32_t material)
		{
			registry.patch<Engine::Transform>(entity,
				[&](Engine::Transform& transform)
				{
					transform.SetPosition(at);
					transform.SetRotation(glm::quat_cast(basis));
					transform.SetScale(scale);
				});
			registry.patch<Engine::MeshRenderer>(entity,
				[&](Engine::MeshRenderer& renderer)
				{
					renderer.Parts[0].MaterialSet = material;
					renderer.Flags = Swim::Render::RenderObjectFlags::Visible;
				});
		};

		for (std::size_t k = 0; k < flame->Jets.size() && k < pipes.size(); ++k)
		{
			const glm::vec3 mouth = position + rotation * pipes[k];
			const float flicker = Wobble(flameClock * 31.0f + static_cast<float>(k) * 9.1f + static_cast<float>(car) * 3.7f);
			const glm::vec3 view = glm::normalize(camera - mouth);

			// The jet turns about its own axis to face the camera.
			glm::vec3 across = glm::cross(view, back);
			across = glm::length(across) > 1e-3f ? glm::normalize(across) : rotation * glm::vec3(1, 0, 0);
			const glm::vec3 face = glm::cross(back, across);
			const float length = (1.25f + 0.55f * flicker) * power;
			const float width = (0.44f + 0.09f * flicker) * (0.5f + 0.5f * power);
			const int frame = static_cast<int>(flameClock * 38.0f + static_cast<float>(k) * 1.7f) % 3;
			show(flame->Jets[k], mouth - back * 0.03f, glm::mat3(back, across, face), { length, width, 1.0f }, jetMaterials[static_cast<std::size_t>(frame)]);

			// The star at the mouth faces the camera.
			const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0, 1, 0), view));
			const glm::vec3 up = glm::cross(view, right);
			const float size = (0.95f + 0.3f * flicker) * power;
			show(flame->Stars[k], mouth + back * 0.06f + view * 0.12f - right * size * 0.5f, glm::mat3(right, up, view), { size, size, 1.0f }, starMaterial);
			middle += mouth / static_cast<float>(std::min(flame->Jets.size(), pipes.size()));
		}

		registry.patch<Engine::Transform>(flame->Light, [&](Engine::Transform& transform) { transform.SetPosition(middle + back * 0.7f); });
		registry.patch<Engine::Light>(flame->Light,
			[&](Engine::Light& light)
			{
				light.Enabled = true;
				light.Intensity = 20.0f * power * (0.85f + 0.3f * Wobble(flameClock * 24.0f));
			});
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

	void RaceFx::Show(const SceneryBurst& burst)
	{
		if (!director)
		{
			return;
		}

		const float s = burst.Size;
		Engine::SimpleParticle p;
		p.Velocity = { burst.Velocity.x, burst.Velocity.y, burst.Velocity.z };
		p.Seed = seed++;

		switch (burst.Kind)
		{
		case SceneryBurst::Splash:
			// A crown of drops, and the mist that hangs after it.
			p.Hint = Engine::ParticleHint::Liquid;
			p.Color = { 0.85f, 0.95f, 1.0f, 0.85f };
			p.Size = 0.16f * s;
			p.SizeVariance = 0.7f;
			p.Spread = 0.75f;
			p.SpeedVariance = 0.6f;
			p.Area = { 1.6f * s, 0.3f, 1.6f * s };
			p.Lifetime = 1.5f;
			p.LifetimeVariance = 0.3f;
			p.Gravity = { 0.0f, -11.0f, 0.0f };
			p.Count = static_cast<std::uint32_t>(90.0f * s);
			director->SpawnParticles(p, F3(burst.Position));
			p.Hint = Engine::ParticleHint::Dust;
			p.Color = { 0.92f, 0.97f, 1.0f, 0.55f };
			p.Size = 1.5f * s;
			p.Velocity = { burst.Velocity.x * 0.5f, burst.Velocity.y * 0.6f, burst.Velocity.z * 0.5f };
			p.Lifetime = 1.3f;
			p.Drag = 0.8f;
			p.Gravity = { 0.0f, -5.0f, 0.0f };
			p.Count = static_cast<std::uint32_t>(16.0f * s);
			p.Seed = seed++;
			director->SpawnParticles(p, F3(burst.Position));
			break;
		case SceneryBurst::Snow:
		case SceneryBurst::Steam:
		case SceneryBurst::Dust:
		case SceneryBurst::Smoke:
		{
			const bool trail = burst.Kind == SceneryBurst::Smoke;
			const glm::vec3 color = burst.Kind == SceneryBurst::Snow ? glm::vec3(0.95f, 0.97f, 1.0f) : burst.Kind == SceneryBurst::Steam ? glm::vec3(0.86f) : burst.Kind == SceneryBurst::Dust ? glm::vec3(0.5f, 0.46f, 0.4f) : burst.Color;
			p.Hint = burst.Kind == SceneryBurst::Snow ? Engine::ParticleHint::Dust : Engine::ParticleHint::Smoke;
			p.Color = { color.r, color.g, color.b, burst.Kind == SceneryBurst::Dust ? 0.4f : 0.75f };
			p.Size = (trail ? 1.7f : 2.4f) * s;
			p.SizeVariance = 0.4f;
			p.Spread = trail ? 0.15f : 0.6f;
			p.SpeedVariance = 0.4f;
			p.Area = trail ? decltype(p.Area){ 0.6f, 0.6f, 0.6f } : decltype(p.Area){ 2.5f * s, 1.2f * s, 2.5f * s };
			p.Lifetime = trail ? 3.4f : 2.2f;
			p.Drag = 1.0f;
			p.Count = static_cast<std::uint32_t>(trail ? 7.0f : 14.0f * s);
			director->SpawnParticles(p, F3(burst.Position));
			break;
		}
		case SceneryBurst::Fire:
			p.Hint = Engine::ParticleHint::Flame;
			p.Color = { 1.0f, 0.5f, 0.12f, 1.0f };
			p.Size = 1.5f * s;
			p.SizeVariance = 0.4f;
			p.Spread = 0.16f;
			p.SpeedVariance = 0.45f;
			p.Area = { 0.5f * s, 0.3f, 0.5f * s };
			p.Lifetime = 0.8f;
			p.Drag = 0.5f;
			p.Emissive = 5.0f;
			p.Rate = 80.0f;
			p.Duration = 0.5f;
			director->SpawnParticles(p, F3(burst.Position));
			break;
		case SceneryBurst::Blast:
			Crash(burst.Position, burst.Velocity, std::min(s * 0.7f, 1.0f), true);
			break;
		case SceneryBurst::Sparks:
			Sparks(burst.Position, glm::normalize(burst.Velocity + glm::vec3(0, 0.01f, 0)), s, burst.Velocity * 0.4f);
			break;
		case SceneryBurst::Firework:
			Firework(burst.Position, burst.Color);
			break;
		default:
			break;
		}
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
