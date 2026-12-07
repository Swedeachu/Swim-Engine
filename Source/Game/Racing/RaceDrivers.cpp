#include "Game/Racing/RaceDrivers.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/RaceCar.h"
#include "Game/Racing/RacingContent.h"
#include "Game/Racing/TrackScenery.h"

#include <algorithm>

namespace Game::Racing
{

	namespace
	{
		constexpr std::size_t MaxDrivers = 4;
		constexpr float Lifetime = 7.0f;
		// Ragdolls' own layer: hits the road, floor and walls only.
		constexpr std::uint32_t DriverLayer = 1u << 12;

		glm::vec3 PartScale(const Engine::RagdollPartShape& shape)
		{
			// The built-in capsule is 0.5 across and 1 tall.
			return { shape.Radius / 0.25f, shape.HalfHeight * 2.0f + shape.Radius * 2.0f, shape.Radius / 0.25f };
		}
	} // namespace

	void RaceDrivers::Start(Engine::Scene& scene)
	{
		started = true;

		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer())
		{
			suit = MakeColorMaterial(*render, "Racing/Driver/Suit", glm::vec3(0.07f, 0.075f, 0.09f), 0.0f, 0.75f);
			helmet = MakeColorMaterial(*render, "Racing/Driver/Helmet", glm::vec3(0.75f, 0.72f, 0.66f), 0.2f, 0.35f);
		}
	}

	void RaceDrivers::Stop(Engine::Scene& scene)
	{
		for (Driver& driver : drivers)
		{
			Remove(scene, driver);
		}

		drivers.clear();
		started = false;
	}

	void RaceDrivers::Remove(Engine::Scene& scene, Driver& driver)
	{
		auto& registry = scene.GetRegistry();

		for (entt::entity& part : driver.Parts)
		{
			if (part != entt::null && registry.valid(part))
			{
				scene.DestroyEntity(part);
			}

			part = entt::null;
		}

		if (auto* world = scene.GetPhysicsWorld())
		{
			driver.Body.Destroy(*world);
		}
	}

	void RaceDrivers::Eject(Engine::Scene& scene, const RaceCar& car)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!started || !world)
		{
			return;
		}

		if (drivers.size() >= MaxDrivers)
		{
			Remove(scene, drivers.front());
			drivers.erase(drivers.begin());
		}

		const glm::vec3 half = car.Tuning.HalfExtents;
		const glm::vec3 forward = car.Forward();
		Engine::RagdollDesc desc;
		// From the driver's seat, already heading out through the screen.
		desc.Pose.Position = car.Position + car.Rotation * glm::vec3(-half.x * 0.35f, half.y * 0.35f, -half.z * 0.15f);
		desc.Pose.Rotation = car.Rotation;
		desc.Seated = true;
		desc.Collision = { DriverLayer, RaceLayers::Road | RaceLayers::Floor | RaceLayers::Wall };
		desc.Velocity = car.PreStepVelocity * 0.75f + forward * 4.0f + glm::vec3(0.0f, 5.5f, 0.0f);
		desc.AngularVelocity = -car.Right() * 5.0f + glm::vec3(0.0f, 1.5f, 0.0f);

		Driver driver;

		if (!driver.Body.Create(*world, desc))
		{
			return;
		}

		driver.Parts.fill(entt::null);

		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer() && render->Meshes)
		{
			const MeshHandle capsule = render->Meshes->Get(Engine::BuiltinMesh::Capsule);

			for (std::size_t i = 0; i < Engine::Ragdoll::PartCount; ++i)
			{
				const auto part = static_cast<Engine::RagdollPart>(i);
				Engine::PhysicsPose pose;
				driver.Body.GetPartPose(*world, part, pose);
				const entt::entity entity = scene.CreateEntity("Driver part");
				scene.AddComponent<Engine::Transform>(entity, Engine::Transform(pose.Position, PartScale(driver.Body.GetPartShape(part)), pose.Rotation));
				Engine::MeshRenderer renderer;
				renderer.Parts.push_back({ capsule, part == Engine::RagdollPart::Head ? helmet : suit });
				renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
				scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
				driver.Parts[i] = entity;
			}
		}

		drivers.push_back(std::move(driver));
	}

	void RaceDrivers::Update(Engine::Scene& scene, float dt)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		auto& registry = scene.GetRegistry();

		for (std::size_t d = 0; d < drivers.size();)
		{
			Driver& driver = drivers[d];
			driver.Age += dt;

			if (driver.Age > Lifetime || !driver.Body.IsValid())
			{
				Remove(scene, driver);
				drivers.erase(drivers.begin() + static_cast<std::ptrdiff_t>(d));
				continue;
			}

			for (std::size_t i = 0; i < Engine::Ragdoll::PartCount; ++i)
			{
				const entt::entity entity = driver.Parts[i];
				Engine::PhysicsPose pose;

				if (entity == entt::null || !registry.valid(entity) || !driver.Body.GetPartPose(*world, static_cast<Engine::RagdollPart>(i), pose))
				{
					continue;
				}

				registry.patch<Engine::Transform>(entity,
					[&](Engine::Transform& transform)
					{
						transform.SetPosition(pose.Position);
						transform.SetRotation(pose.Rotation);
					});
			}

			++d;
		}
	}

} // namespace Game::Racing
