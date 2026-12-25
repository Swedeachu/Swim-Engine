#include "Director.h"

#include "Behaviors/BallShooter.h"
#include "Behaviors/Motion.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Runtime/Spawning.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/SceneCommandBuffer.h"

#include <algorithm>
#include <cmath>
#include <limits>

// What comes into the sandbox while it runs: balls, shapes, water and what floats on it.
namespace Sandbox
{

	void Director::RecordImpact(float impulse, const glm::vec3& position)
	{
		++impacts;
		strongestImpact = std::max(strongestImpact, impulse);
		PlayImpactSound(impulse, position);
	}

	void Director::SpawnBallAt(const glm::vec3& position, const glm::vec3& velocity)
	{
		const auto mesh = Shape(*scene, Engine::BuiltinMesh::Sphere);
		const std::uint32_t material = Material(*scene, "Rain ball", Engine::SrgbColor(250, 180, 70), 0.0f, 0.3f, glm::vec3(0.0f));
		++spawned;
		scene->GetCommandBuffer().Create(
			[position, velocity, mesh, material](Engine::Scene& owner, entt::entity ball)
			{
				owner.SetEntityName(ball, "Rain ball");
				owner.AddComponent<Engine::Transform>(ball, Engine::Transform(position, glm::vec3(0.5f)));
				Engine::MeshRenderer renderer;
				renderer.Parts.push_back({ mesh, material });
				owner.AddComponent<Engine::MeshRenderer>(ball, std::move(renderer));
				Engine::AddSphereBody(owner, ball, Engine::RigidbodyType::Dynamic, 0.5f, 2.0f);
				owner.GetRegistry().get<Engine::Rigidbody>(ball).SetInitialLinearVelocity(velocity);
				owner.AddTag(ball, Engine::Tags::Projectile);
				owner.AddTag(ball, Tags::Spawned);
				owner.EmplaceBehavior<Lifetime>(ball, 10.0f);
				owner.EmplaceBehavior<Projectile>(ball);
			});
	}

	void Director::SpawnBalls(std::uint32_t count)
	{
		std::uniform_real_distribution<float> spread(-2.5f, 2.5f);

		for (std::uint32_t i = 0; i < count; ++i)
		{
			SpawnBallAt(DropPoint + glm::vec3(spread(random), 7.0f + 0.4f * static_cast<float>(i), spread(random)),
				glm::vec3(0.0f, -1.0f, 0.0f));
		}
	}

	entt::entity Director::SpawnPrimitive(Engine::BuiltinMesh mesh)
	{
		glm::vec3 position = DropPoint + glm::vec3(0.0f, 6.0f, 2.0f);

		if (const auto* cameras = scene->GetCameraSystem())
		{
			const auto& camera = cameras->GetCamera();
			position = camera.GetPosition() + camera.GetForward() * 4.0f;
			position.y = std::max(position.y, 1.0f);
		}

		std::uniform_real_distribution<float> hue(0.0f, 1.0f);
		const float h = hue(random);
		const glm::vec3 color{ 0.5f + 0.5f * std::cos(6.2831f * h), 0.5f + 0.5f * std::cos(6.2831f * (h + 0.33f)),
			0.5f + 0.5f * std::cos(6.2831f * (h + 0.67f)) };
		const std::uint32_t material = Material(*scene, "Spawned " + std::to_string(spawned % 8), color, (spawned % 2) ? 0.0f : 1.0f, 0.35f);
		const entt::entity entity = Engine::SpawnMesh(*scene,
			{ "Spawned " + std::string(mesh == Engine::BuiltinMesh::Cube ? "cube" : "shape"), Shape(*scene, mesh), material, position,
				glm::vec3(0.8f), glm::quat(1, 0, 0, 0), Swim::Render::RenderObjectFlags::Default,
				{ Tags::Spawned, Engine::Tags::Dynamic } });

		switch (mesh)
		{
		case Engine::BuiltinMesh::Sphere:
			Engine::AddSphereBody(*scene, entity, Engine::RigidbodyType::Dynamic, 0.5f, 2.0f);
			break;
		case Engine::BuiltinMesh::Capsule:
			Engine::AddCapsuleBody(*scene, entity, Engine::RigidbodyType::Dynamic, 0.25f, 0.25f, 1.5f);
			break;
		default:
			Engine::AddBoxBody(*scene, entity, Engine::RigidbodyType::Dynamic, glm::vec3(0.5f), 2.0f);
			break;
		}

		++spawned;
		return entity;
	}

	void Director::SetWaves(bool on, glm::vec2 center, float halfSize, float height, float amplitude)
	{
		if (!waveWater)
		{
			return;
		}

		auto* world = scene->GetPhysicsWorld();

		if (world && waveFluid)
		{
			world->RemoveFluidVolume(waveFluid);
			waveFluid = {};
		}

		waveWater->Enabled = on;

		if (!on)
		{
			return;
		}

		if (ocean)
		{
			ocean->Enabled = false;
		}

		auto& settings = waveWater->Settings;
		const float inf = std::numeric_limits<float>::max();
		settings.Waves.Height = height;
		settings.Waves.Amplitude = std::max(amplitude, 0.0f);
		settings.BoundsMin =
			halfSize > 0.0f ? std::array<float, 2>{ center.x - halfSize, center.y - halfSize } : std::array<float, 2>{ -inf, -inf };
		settings.BoundsMax =
			halfSize > 0.0f ? std::array<float, 2>{ center.x + halfSize, center.y + halfSize } : std::array<float, 2>{ inf, inf };

		if (!world)
		{
			return;
		}

		// The water and the physics share the waves and the clock (simulated seconds).
		waveWater->Clock = [world]
		{
			return world->GetSimulationTime();
		};
		Engine::FluidVolumeDesc fluid;
		fluid.Surface = Engine::MakeFluidSurface(waveWater->GetWaves());
		fluid.SurfaceHeight = height;
		fluid.BoundsMin = glm::vec3(settings.BoundsMin[0], -inf, settings.BoundsMin[1]);
		fluid.BoundsMax = glm::vec3(settings.BoundsMax[0], inf, settings.BoundsMax[1]);
		waveFluid = world->AddFluidVolume(std::move(fluid));
	}

	void Director::SetOcean(bool on, float height, float windSpeed)
	{
		if (!ocean)
		{
			return;
		}

		auto* world = scene->GetPhysicsWorld();

		if (world && waveFluid)
		{
			world->RemoveFluidVolume(waveFluid);
			waveFluid = {};
		}

		ocean->Enabled = on;

		if (!on)
		{
			return;
		}

		if (waveWater)
		{
			waveWater->Enabled = false;
		}

		ocean->Settings.Height = height;
		ocean->Simulation->Settings.WindSpeed = std::max(windSpeed, 0.1f);

		if (world)
		{
			Engine::FluidVolumeDesc fluid;
			fluid.Surface = Engine::MakeOceanFluidSurface(ocean->Simulation, height);
			fluid.SurfaceHeight = height;
			waveFluid = world->AddFluidVolume(std::move(fluid));
		}
	}

	void Director::SpawnFloaters(std::uint32_t count, glm::vec3 around)
	{
		std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
		std::uniform_real_distribution<float> hue(0.0f, 1.0f);

		for (std::uint32_t i = 0; i < count; ++i)
		{
			const int kind = static_cast<int>(spawned % 3);
			const auto mesh = kind == 0 ? Engine::BuiltinMesh::Cube
				: kind == 1				? Engine::BuiltinMesh::Sphere
										: Engine::BuiltinMesh::Capsule;
			const float h = hue(random);
			const glm::vec3 color{ 0.5f + 0.5f * std::cos(6.2831f * h), 0.5f + 0.5f * std::cos(6.2831f * (h + 0.33f)),
				0.5f + 0.5f * std::cos(6.2831f * (h + 0.67f)) };
			const std::uint32_t material = Material(*scene, "Floater " + std::to_string(spawned % 8), color, 0.0f, 0.5f);
			const glm::vec3 position = around + glm::vec3(unit(random) * 4.0f, 1.5f + 0.6f * float(i % 5), unit(random) * 4.0f);
			const glm::vec3 scale = kind == 2 ? glm::vec3(0.6f, 1.2f, 0.6f) : glm::vec3(0.8f);
			const entt::entity entity = Engine::SpawnMesh(*scene,
				{ "Floater", Shape(*scene, mesh), material, position, scale,
					glm::angleAxis(unit(random) * 3.14159f, glm::normalize(glm::vec3(unit(random), 1.0f, unit(random)))),
					Swim::Render::RenderObjectFlags::Default, { Tags::Spawned, Engine::Tags::Dynamic } });
			Engine::Rigidbody body;
			body.type = Engine::RigidbodyType::Dynamic;
			body.buoyant = true;

			// Half to two thirds as dense as water: they float, the figures low in it.
			if (kind == 0)
			{
				body.collider.type = Engine::ColliderType::Box;
				body.collider.box.halfExtents = glm::vec3(0.5f);
				body.mass = 0.512f * 450.0f;
			}
			else if (kind == 1)
			{
				body.collider.type = Engine::ColliderType::Sphere;
				body.collider.sphere.radius = 0.5f;
				body.mass = 0.268f * 500.0f;
			}
			else
			{
				body.collider.type = Engine::ColliderType::Capsule;
				body.collider.capsule.radius = 0.5f;
				body.collider.capsule.halfHeight = 0.25f;
				body.mass = 0.283f * 650.0f;
			}

			// Thrown in: a toss toward the middle with some spin.
			body.SetInitialLinearVelocity(glm::vec3(unit(random) * 3.0f, 2.0f + 2.0f * hue(random), unit(random) * 3.0f));
			body.SetInitialAngularVelocity(glm::vec3(unit(random), unit(random), unit(random)) * 3.0f);
			scene->AddComponent<Engine::Rigidbody>(entity, body);
			scene->AddTag(entity, Engine::Tags::Physics);
			++spawned;
		}
	}

	void Director::SpawnCutouts(float far)
	{
		auto* render = scene->GetRenderServices();
		const auto* cameras = scene->GetCameraSystem();

		if (!render || !render->HasRenderer() || !cameras || !scene->GetContent())
		{
			return;
		}

		const std::uint32_t material = scene->GetContent()->GetMaterial("Materials/Flower.swimmat");
		const auto mesh = render->Meshes->Get(Engine::BuiltinMesh::Plane);
		const auto& camera = cameras->GetCamera();
		glm::vec3 forward = camera.GetForward();
		forward.y = 0.0f;
		forward = glm::length(forward) > 1.0e-3f ? glm::normalize(forward) : glm::vec3(0, 0, -1);
		const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0)));
		const glm::quat upright = glm::angleAxis(glm::radians(90.0f), glm::vec3(1, 0, 0));

		for (float d = 8.0f; d <= far; d *= 1.06f)
		{
			for (int i = -6; i <= 6; ++i)
			{
				const float spread = d * 0.05f * float(i);
				const glm::vec3 at = camera.GetPosition() + forward * d + right * spread;

				for (int card = 0; card < 2; ++card)
				{
					const glm::quat turn =
						glm::angleAxis(glm::radians(45.0f + 90.0f * card + 7.0f * float(i)), glm::vec3(0, 1, 0)) * upright;
					Engine::SpawnMesh(*scene,
						{ "Flower card", mesh, material, glm::vec3(at.x, 0.5f, at.z), glm::vec3(1.0f), turn,
							Swim::Render::RenderObjectFlags::Default | Swim::Render::RenderObjectFlags::Static, { Engine::Tags::Static } });
				}
			}
		}
	}

} // namespace Sandbox
