#include "Playground.h"

#include "Engine/Components/Sea.h"
#include "Engine/Components/Transform.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Physics/PhysicsBuoyancy.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Renderer/Features/Ocean.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneCommandBuffer.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"

#include <algorithm>
#include <cmath>

namespace WaterPlayground
{

	namespace
	{

		constexpr Engine::SceneAudio::Group Groups[] = {
			{ "explosion", "explosion_?.wav", 1.0f, 0.06f, 6, 0.02f, 14.0f, 400.0f },
			{ "plume", "plume_?.wav", 0.8f, 0.06f, 5, 0.02f, 10.0f, 220.0f },
			{ "splash", "splash_?.wav", 0.75f, 0.1f, 8, 0.02f, 5.0f, 110.0f },
		};

	} // namespace

	void Playground::ApplyRendering()
	{
		auto* render = scene->GetRenderServices();

		if (!render || !render->Settings)
		{
			return;
		}

		auto& settings = *render->Settings;
		saved = settings;
		auto& reflections = settings.ScreenSpace.Reflections;
		reflections.Enabled = true;
		reflections.MaxDistance = 70.0f;
		reflections.MaxSteps = 96;
		reflections.HalfResolution = true;
		reflections.Temporal = true;
		reflections.DistanceFade = 0.15f;
		reflections.EdgeFade = 0.05f;
		reflections.Thickness = 0.1f;
		settings.ScreenSpace.AmbientOcclusion.HalfResolution = true;
		settings.Shadow.AtlasSize = 8192;
		settings.Shadow.CascadeResolution = 4096;
	}

	int Playground::Init()
	{
		ApplyRendering();

		if (auto* render = scene->GetRenderServices(); render && render->HasRenderer())
		{
			pyro = std::make_shared<Engine::PyroVolumes>();
			render->Renderer->AddFeature(pyro);
			Engine::VfxDirector::Targets targets;
			targets.Particles = &render->Renderer->GetParticles();
			targets.Lights = &render->Renderer->GetLights();
			targets.Pyro = pyro;
			effects = std::make_unique<Engine::VfxDirector>(std::move(targets));
		}

		auto& registry = scene->GetRegistry();

		for (const Engine::EntityRef drop : Drops)
		{
			const entt::entity entity = Engine::ResolveEntity(*scene, drop);

			if (entity == entt::null || !registry.all_of<Engine::Rigidbody>(entity))
			{
				continue;
			}

			Model model;
			model.Body = registry.get<Engine::Rigidbody>(entity);
			model.Body.body = {}; // The copies get bodies of their own.
			model.Body.dirty = true;
			model.Scale = registry.get<Engine::Transform>(entity).GetScale();

			if (const auto* mesh = registry.try_get<Engine::MeshRenderer>(entity))
			{
				model.Mesh = *mesh;
			}

			models.push_back(std::move(model));
		}

		for (const auto [entity, body] : registry.view<Engine::Rigidbody>().each())
		{
			if (body.buoyant)
			{
				floaters.push_back(entity);
			}
		}

		sounds.Start(scene->GetAudio(), "Ocean", Groups);
		calmLoop = sounds.AddLoop("sea_calm_loop", Engine::AudioBus::Ambient, 0.0f);
		stormLoop = sounds.AddLoop("sea_storm_loop", Engine::AudioBus::Ambient, 0.0f);
		windLoop = sounds.AddLoop("wind_loop", Engine::AudioBus::Ambient, 0.0f);
		help = std::make_unique<Engine::UiPage>(*scene, "Assets/Ui/Help.swimprefab");
		return 0;
	}

	std::optional<glm::vec3> Playground::PointUnderMouse() const
	{
		const auto* cameras = scene->GetCameraSystem();
		const auto* sea = Engine::FindSea(*scene);

		if (!input || !cameras || !sea || !sea->Surface)
		{
			return std::nullopt;
		}

		constexpr float MaxDistance = 250.0f;
		const auto mouse = input->GetMousePosition();
		const auto ray = cameras->ScreenPointToRay(mouse.X, mouse.Y);
		const auto hit = scene->Raycast(ray.Origin, ray.Direction, MaxDistance);
		const float limit = hit ? hit->Distance : MaxDistance;

		// March to the first point under the waves.
		for (float distance = 0.5f; distance < limit; distance += 0.5f)
		{
			const glm::vec3 point = ray.At(distance);
			const float height = sea->Surface->Simulation->SampleSurface(point.x, point.z, sea->Surface->Settings.Height).SurfaceHeight;

			if (point.y <= height)
			{
				return glm::vec3(point.x, height, point.z);
			}
		}

		return hit ? std::optional(hit->Position) : std::nullopt;
	}

	void Playground::UpdateSounds(float dt)
	{
		// Quieter from high up, where the wind takes over.
		const auto* sea = Engine::FindSea(*scene);
		const float target = sea ? glm::smoothstep(CalmWind - 1.0f, StormWind, sea->WindSpeed) : 0.0f;
		storm += (target - storm) * (1.0f - std::exp(-dt * 0.8f));
		const float height = cameraSystem ? std::max(cameraSystem->GetCamera().GetPosition().y, 0.0f) : 0.0f;
		const float near = 1.0f / (1.0f + height * 0.02f);
		sounds.SetLoop(calmLoop, 0.85f * near * std::sqrt(1.0f - storm));
		sounds.SetLoop(stormLoop, 0.95f * near * std::sqrt(storm));
		sounds.SetLoop(windLoop, 0.08f + 0.5f * storm + 0.2f * (1.0f - near), 0.8f + 0.4f * storm);

		const auto* world = scene->GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		auto& registry = scene->GetRegistry();
		std::erase_if(wet,
			[&](entt::entity entity)
			{
				return !registry.valid(entity);
			});

		for (const entt::entity entity : floaters)
		{
			const auto* body = registry.valid(entity) ? registry.try_get<Engine::Rigidbody>(entity) : nullptr;
			const auto* state = body && body->body ? world->GetBuoyancyState(body->body) : nullptr;
			glm::vec3 velocity(0.0f);

			if (!state || !world->GetLinearVelocity(body->body, velocity))
			{
				continue;
			}

			if (state->Submerged < 0.02f)
			{
				wet.erase(entity);
			}
			else if (state->Submerged > 0.1f && wet.insert(entity).second && velocity.y < -1.2f)
			{
				const float force = std::clamp(-velocity.y / 12.0f, 0.0f, 1.0f);
				sounds.PlayAt("splash", registry.get<Engine::Transform>(entity).GetWorldPosition(registry), 0.3f + 0.7f * force,
					1.15f - 0.3f * force);
			}
		}
	}

	void Playground::Explode(const glm::vec3& position)
	{
		sounds.PlayAt("explosion", position);
		sounds.PlayAt("plume", position);

		if (effects)
		{
			using Style = Engine::VfxDirector::ExplosionStyle;
			Engine::VfxDirector::ExplosionDesc explosion;
			explosion.Position = { position.x, position.y + 1.0f, position.z };
			explosion.Size = ExplosionSize;
			explosion.Intensity = ExplosionBrightness;
			explosion.GroundHeight = position.y;
			explosion.Style = explosions++ % 2 == 0 ? Style::Standard : Style::Fiery;
			effects->SpawnExplosion(explosion);
			Engine::VfxDirector::SplashDesc splash;
			splash.Position = { position.x, position.y, position.z };
			splash.Velocity = { 0.0f, -14.0f, 0.0f };
			splash.Size = 3.0f;
			effects->SpawnSplash(splash);
		}

		auto* world = scene->GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		auto& registry = scene->GetRegistry();
		// From a little below, so things are thrown up.
		const glm::vec3 centre = position - glm::vec3(0.0f, 1.5f, 0.0f);

		for (const entt::entity entity : floaters)
		{
			const auto* body = registry.valid(entity) ? registry.try_get<Engine::Rigidbody>(entity) : nullptr;

			if (!body || !body->body)
			{
				continue;
			}

			const glm::vec3 offset = registry.get<Engine::Transform>(entity).GetWorldPosition(registry) - centre;
			const float distance = glm::length(offset);

			if (distance < BlastRadius && distance > 0.01f)
			{
				const float speed = BlastSpeed * (1.0f - distance / BlastRadius);
				world->AddForce(body->body, offset / distance * speed, Engine::ForceMode::VelocityChange);
			}
		}
	}

	void Playground::Drop(const glm::vec3& position)
	{
		if (models.empty())
		{
			return;
		}

		std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
		const Model& model = models[dropped++ % models.size()];
		const float angle = unit(random) * 3.1f;
		const float x = unit(random);
		const float z = unit(random);
		const entt::entity entity = scene->CreateEntity("Dropped");
		scene->AddComponent<Engine::Transform>(
			entity, Engine::Transform(position, model.Scale, glm::angleAxis(angle, glm::normalize(glm::vec3(x, 1.1f, z)))));
		scene->AddComponent<Engine::MeshRenderer>(entity, model.Mesh);
		scene->AddComponent<Engine::Rigidbody>(entity, model.Body);
		floaters.push_back(entity);

		if (floaters.size() > static_cast<std::size_t>(MostFloaters))
		{
			scene->GetCommandBuffer().Destroy(floaters.front());
			floaters.pop_front();
		}
	}

	void Playground::Update(double dt)
	{
		help->Update(static_cast<float>(dt));
		const auto* render = scene->GetRenderServices();

		if (input && !(render && render->Ui && render->Ui->IsCapturingInput()))
		{
			using Swim::Platform::KeyCode;

			if (auto* sea = Engine::FindSea(*scene))
			{
				if (input->IsKeyTriggered(KeyCode::Num1))
				{
					sea->WindSpeed = CalmWind;
				}
				else if (input->IsKeyTriggered(KeyCode::Num2))
				{
					sea->WindSpeed = WindyWind;
				}
				else if (input->IsKeyTriggered(KeyCode::Num3))
				{
					sea->WindSpeed = StormWind;
				}
			}

			const bool explode = input->IsMouseButtonTriggered(Swim::Platform::MouseButton::Left);

			if (explode || input->IsKeyTriggered(KeyCode::F))
			{
				if (const auto point = PointUnderMouse(); point && explode)
				{
					Explode(*point);
				}
				else if (point)
				{
					Drop(*point + glm::vec3(0.0f, DropHeight, 0.0f));
				}
			}
		}

		UpdateSounds(static_cast<float>(dt));

		if (effects)
		{
			const glm::vec3 eye = cameraSystem ? cameraSystem->GetCamera().GetPosition() : glm::vec3(0.0f);
			effects->Update(static_cast<float>(dt), { eye.x, eye.y, eye.z });
		}
	}

	int Playground::Exit()
	{
		sounds.Stop();
		help.reset();
		effects.reset();

		if (auto* render = scene->GetRenderServices(); render && render->Renderer && pyro)
		{
			render->Renderer->RemoveFeature(pyro.get());
		}

		pyro.reset();

		if (auto* render = scene->GetRenderServices(); render && render->Settings && saved)
		{
			*render->Settings = *saved;
		}

		saved.reset();
		return 0;
	}

} // namespace WaterPlayground

SWIM_GAME(WaterPlayground)
{
	using WaterPlayground::Playground;
	types.Behavior<Playground>("Playground", { .Category = "Water Playground", .Tooltip = "Explosions and things to drop on the scene's Sea." })
		.Field("Drops", &Playground::Drops, { .Tooltip = "Entities with a floating Rigidbody: F drops copies of them, one after the other." })
		.Field("DropHeight", &Playground::DropHeight, { .Tooltip = "Metres above the water.", .Min = 0.0, .Max = 50.0, .Step = 0.05 })
		.Field("MostFloaters", &Playground::MostFloaters, { .Tooltip = "The oldest one goes when there are more.", .Min = 1.0, .Max = 500.0 })
		.Field("BlastRadius", &Playground::BlastRadius, { .Tooltip = "Metres within which an explosion throws things.", .Min = 0.1, .Step = 0.1 })
		.Field("BlastSpeed", &Playground::BlastSpeed, { .Tooltip = "Metres per second at its centre.", .Min = 0.0, .Step = 0.1 })
		.Field("ExplosionSize", &Playground::ExplosionSize, { .Min = 0.1, .Max = 40.0, .Step = 0.05 })
		.Field("ExplosionBrightness", &Playground::ExplosionBrightness, { .Min = 0.0, .Step = 0.01 })
		.Field("CalmWind", &Playground::CalmWind, { .Tooltip = "Key 1, metres per second.", .Min = 0.1, .Max = 40.0, .Step = 0.05 })
		.Field("WindyWind", &Playground::WindyWind, { .Tooltip = "Key 2.", .Min = 0.1, .Max = 40.0, .Step = 0.05 })
		.Field("StormWind", &Playground::StormWind, { .Tooltip = "Key 3.", .Min = 0.1, .Max = 40.0, .Step = 0.05 });
}
