#include "Game/Racing/ShowCar.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RacingContent.h"

#include <glm/gtc/constants.hpp>

namespace Game::Racing
{

	void ShowCar::Spawn(Engine::Scene& scene, BodyStyle value, const glm::vec3& paint, const std::string& paintKey)
	{
		Destroy(scene);
		style = value;
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		const CarMeshes& meshes = GetCarMeshes(*render, style);
		const std::uint32_t material = GetCarMaterial(*render, paintKey, paint, StripeFor(paint));
		const auto flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
		body = scene.CreateEntity("Show car");
		scene.AddComponent<Engine::Transform>(body, Engine::Transform());
		Engine::MeshRenderer renderer;
		renderer.Parts.push_back({ meshes.Body, material });
		renderer.Flags = flags;
		scene.AddComponent<Engine::MeshRenderer>(body, std::move(renderer));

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
	}

	void ShowCar::Place(Engine::Scene& scene, const glm::vec3& position, const glm::quat& rotation)
	{
		auto& registry = scene.GetRegistry();

		if (!registry.valid(body))
		{
			return;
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

			if (local[i].x < 0.0f)
			{
				wheelRotation = wheelRotation * glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0));
			}

			registry.patch<Engine::Transform>(wheels[i],
				[&](Engine::Transform& transform)
				{
					transform.SetPosition(centre + rotation * local[i]);
					transform.SetRotation(wheelRotation);
				});
		}
	}

} // namespace Game::Racing
