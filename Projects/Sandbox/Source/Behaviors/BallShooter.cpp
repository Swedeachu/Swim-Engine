#include "Behaviors/BallShooter.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneCommandBuffer.h"
#include "Behaviors/Motion.h"
#include "Engine/Runtime/Spawning.h"
#include "SandboxTags.h"
#include "Director.h"

#include <array>

namespace Sandbox
{

	BallShooter::BallShooter(Engine::Scene* sceneValue, entt::entity owner) : Behavior(sceneValue, owner)
	{
	}

	void BallShooter::Update(double dt)
	{
		cooldown -= static_cast<float>(dt);

		if (!input)
		{
			return;
		}

		using Swim::Platform::KeyCode;
		// F only (held = repeat fire); the mouse buttons belong to the UI and the camera.
		const bool gated = IsUiCapturing(*scene);
		const bool key = input->IsKeyDown(KeyCode::F) && cooldown <= 0.0f;

		if (!gated && key)
		{
			Fire();
			cooldown = Interval;
		}
	}

	void BallShooter::Fire()
	{
		auto* render = scene->GetRenderServices();
		auto* cameras = scene->GetCameraSystem();

		if (!cameras)
		{
			return;
		}

		const auto& camera = cameras->GetCamera();
		const glm::vec3 forward = camera.GetForward();
		const glm::vec3 position = camera.GetPosition() + forward * 1.2f;
		// Headless (no renderer): the ball still simulates, without a GPU mesh.
		std::uint32_t material = 0;
		Engine::MeshLibrary::MeshHandle mesh;

		if (render && render->HasRenderer())
		{
			static const std::array<glm::vec3, 6> colors{ Engine::SrgbColor(240, 90, 60), Engine::SrgbColor(250, 200, 60), Engine::SrgbColor(80, 200, 120),
				Engine::SrgbColor(70, 140, 250), Engine::SrgbColor(190, 90, 230), Engine::SrgbColor(240, 240, 240) };
			const auto& color = colors[fired % colors.size()];
			material =
				Engine::NamedMaterial(*render->Materials, "Ball " + std::to_string(fired % colors.size()), color, fired % 3 == 0 ? 1.0f : 0.0f, 0.25f);
			mesh = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
		}

		++fired;
		scene->GetCommandBuffer().Create(
			[position, forward, speed = Speed, life = Life, material, mesh](Engine::Scene& owner, entt::entity ball)
			{
				owner.SetEntityName(ball, "Ball");
				owner.AddComponent<Engine::Transform>(ball, Engine::Transform(position, glm::vec3(0.4f)));
				Engine::MeshRenderer renderer;
				renderer.Parts.push_back({ mesh, material });
				owner.AddComponent<Engine::MeshRenderer>(ball, std::move(renderer));
				Engine::AddSphereBody(owner, ball, Engine::RigidbodyType::Dynamic, 0.5f, 2.0f); // Mesh-local: 0.2 m at scale 0.4.
				owner.GetRegistry().get<Engine::Rigidbody>(ball).SetInitialLinearVelocity(forward * speed);
				owner.AddTag(ball, Engine::Tags::Projectile);
				owner.AddTag(ball, Tags::Spawned);
				owner.EmplaceBehavior<Lifetime>(ball, life);
				owner.EmplaceBehavior<Projectile>(ball);
			});
	}

	int Projectile::Awake()
	{
		EnableCollisionCallBacks(true);
		return 0;
	}

	void Projectile::OnCollisionEnter(const Engine::BehaviorCollision& collision)
	{
		if (auto* director = Director::Current())
		{
			director->RecordImpact(collision.Impulse, collision.Position);
		}
	}

} // namespace Sandbox
