#include "Game/Racing/ShowCar.h"

#include "Engine/Components/ReflectionProbe.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RacingContent.h"

#include <glm/gtc/constants.hpp>

namespace Game::Racing
{

	void ShowCar::Spawn(Engine::Scene& scene, BodyStyle value, const CarLook& look)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			Destroy(scene);
			return;
		}

		// The old car goes only after the new one exists and stands where it stood (destroyed
		// first, the new entities could reuse its ids and draw the old model for a frame).
		const entt::entity oldBody = body;
		const std::array<entt::entity, 4> oldWheels = wheels;
		const bool wasPlaced = placed && body != entt::null;
		style = value;
		const CarMeshes& meshes = GetCarMeshes(*render, style);
		const std::uint32_t material = GetCarMaterial(*render, look);
		const auto flags = wasPlaced ? Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows : Swim::Render::RenderObjectFlags::None;
		hidden = !wasPlaced;
		body = scene.CreateEntity("Show car");
		scene.AddComponent<Engine::Transform>(body, Engine::Transform());
		Engine::MeshRenderer renderer;
		renderer.Parts.push_back({ meshes.Body, material });
		renderer.Flags = flags;
		scene.AddComponent<Engine::MeshRenderer>(body, std::move(renderer));

		if (mirrors)
		{
			Engine::ReflectionProbe probe;
			probe.CaptureNear = 0.3f;
			probe.Priority = 4.0f;
			probe.Offset = glm::vec3(0.0f, 0.4f, 0.0f);
			scene.AddComponent<Engine::ReflectionProbe>(body, probe);
		}

		for (int i = 0; i < 4; ++i)
		{
			const entt::entity wheel = scene.CreateEntity("Show car wheel");
			scene.AddComponent<Engine::Transform>(wheel, Engine::Transform());
			Engine::MeshRenderer wheelRenderer;
			wheelRenderer.Parts.push_back({ i < 2 ? meshes.WheelFront : meshes.WheelRear, material });
			wheelRenderer.Flags = flags;
			scene.AddComponent<Engine::MeshRenderer>(wheel, std::move(wheelRenderer));
			wheels[static_cast<std::size_t>(i)] = wheel;
		}

		if (wasPlaced)
		{
			Place(scene, lastPosition, lastRotation, lastSpin);
		}

		auto& registry = scene.GetRegistry();

		if (registry.valid(oldBody))
		{
			scene.DestroyEntity(oldBody);
		}

		for (const entt::entity wheel : oldWheels)
		{
			if (registry.valid(wheel))
			{
				scene.DestroyEntity(wheel);
			}
		}
	}

	void ShowCar::Destroy(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();

		if (registry.valid(body))
		{
			scene.DestroyEntity(body);
		}

		for (entt::entity& wheel : wheels)
		{
			if (registry.valid(wheel))
			{
				scene.DestroyEntity(wheel);
			}

			wheel = entt::null;
		}

		body = entt::null;
		placed = false;
	}

	void ShowCar::Place(Engine::Scene& scene, const glm::vec3& position, const glm::quat& rotation, float wheelSpin)
	{
		auto& registry = scene.GetRegistry();

		if (!registry.valid(body))
		{
			return;
		}

		placed = true;
		lastPosition = position;
		lastRotation = rotation;
		lastSpin = wheelSpin;

		if (hidden)
		{
			hidden = false;
			const auto flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;

			for (const entt::entity entity : { body, wheels[0], wheels[1], wheels[2], wheels[3] })
			{
				if (registry.valid(entity) && registry.all_of<Engine::MeshRenderer>(entity))
				{
					registry.patch<Engine::MeshRenderer>(entity, [&](Engine::MeshRenderer& renderer) { renderer.Flags = flags; });
				}
			}
		}

		const glm::vec3 half = BodyHalfExtents(style);
		const glm::vec3 centre = position + rotation * glm::vec3(0.0f, half.y + BodyClearance(style), 0.0f);
		registry.patch<Engine::Transform>(body,
			[&](Engine::Transform& transform)
			{
				transform.SetPosition(centre);
				transform.SetRotation(rotation);
			});
		const auto local = WheelPositions(style);

		for (std::size_t i = 0; i < 4 && i < local.size(); ++i)
		{
			if (!registry.valid(wheels[i]))
			{
				continue;
			}

			glm::quat wheelRotation = rotation;

			const bool left = local[i].x < 0.0f;

			if (left)
			{
				wheelRotation = wheelRotation * glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0));
			}

			wheelRotation = wheelRotation * glm::angleAxis(left ? wheelSpin : -wheelSpin, glm::vec3(1, 0, 0));

			registry.patch<Engine::Transform>(wheels[i],
				[&](Engine::Transform& transform)
				{
					transform.SetPosition(centre + rotation * local[i]);
					transform.SetRotation(wheelRotation);
				});
		}
	}

} // namespace Game::Racing
