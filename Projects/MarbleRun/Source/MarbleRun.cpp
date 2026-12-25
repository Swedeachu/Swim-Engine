#include "MarbleRun.h"
#include "RingGlow.h"

#include "Engine/Components/Transform.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Systems/Entity/BehaviorComponents.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneCommandBuffer.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace MarbleRun
{

	using Engine::Rigidbody;
	using Engine::Transform;
	using Swim::Platform::KeyCode;

	namespace
	{

		// Calls `visit` with every T of the scene.
		template <typename T, typename Visit> void Each(Engine::Scene& scene, Visit visit)
		{
			for (const entt::entity entity : scene.GetRegistry().view<Engine::BehaviorComponents>())
			{
				if (T* behavior = scene.GetBehavior<T>(entity))
				{
					visit(*behavior);
				}
			}
		}

		// Where the marble is; false without one.
		bool FindMarble(Engine::Scene& scene, glm::vec3& position)
		{
			bool found = false;
			Each<Marble>(scene,
				[&](Marble& marble)
				{
					if (const Transform* transform = marble.GetTransform())
					{
						position = transform->GetWorldPosition(scene.GetRegistry());
						found = true;
					}
				});
			return found;
		}

		int CountGems(Engine::Scene& scene)
		{
			int count = 0;
			Each<Gem>(scene,
				[&](Gem&)
				{
					++count;
				});
			return count;
		}

	} // namespace

	// --- Marble -----------------------------------------------------------------------

	int Marble::Init()
	{
		if (const Transform* transform = GetTransform())
		{
			start = transform->GetPosition();
		}

		return 0;
	}

	void Marble::Update(double)
	{
		// Seen by the next fixed step, however many frames there are to one.
		if (GetInput() && GetInput()->IsKeyTriggered(KeyCode::Space))
		{
			jump = true;
		}

		if (const Transform* transform = GetTransform(); transform && transform->GetPosition().y < FallLimit)
		{
			Restart();
		}
	}

	void Marble::FixedUpdate(unsigned int)
	{
		auto* world = GetScene().GetPhysicsWorld();
		const auto* body = GetScene().GetRegistry().try_get<Rigidbody>(GetEntity());
		glm::vec3 velocity(0.0f);

		if (!world || !body || !world->GetLinearVelocity(body->body, velocity))
		{
			return;
		}

		const auto held = [this](KeyCode a, KeyCode b)
		{
			return GetInput() && (GetInput()->IsKeyDown(a) || GetInput()->IsKeyDown(b)) ? 1.0f : 0.0f;
		};
		const glm::vec3 wish(held(KeyCode::D, KeyCode::Right) - held(KeyCode::A, KeyCode::Left), 0.0f,
			held(KeyCode::S, KeyCode::Down) - held(KeyCode::W, KeyCode::Up));

		if (glm::length(wish) > 0.0f)
		{
			const glm::vec3 direction = glm::normalize(wish);

			// Pushing ends at the top speed; what a slope adds stays.
			if (glm::dot(velocity, direction) < TopSpeed)
			{
				world->AddForce(body->body, direction * Push, Engine::ForceMode::Acceleration);
			}
		}

		if (std::exchange(jump, false) && OnGround())
		{
			world->SetLinearVelocity(body->body, { velocity.x, JumpSpeed, velocity.z });
		}
	}

	bool Marble::OnGround() const
	{
		const Transform* transform = GetTransform();

		if (!transform)
		{
			return false;
		}

		// From just under the ball, so that it does not find itself.
		const float radius = transform->GetScale().y * 0.5f;
		const glm::vec3 under = transform->GetPosition() - glm::vec3(0.0f, radius + 0.02f, 0.0f);
		return GetScene().Raycast(under, glm::vec3(0.0f, -1.0f, 0.0f), 0.15f).has_value();
	}

	void Marble::Restart()
	{
		auto& registry = GetScene().GetRegistry();
		auto* body = registry.try_get<Rigidbody>(GetEntity());

		if (Transform* transform = GetTransform())
		{
			transform->SetPosition(start);
		}

		// A new body at the start, at rest.
		if (body)
		{
			body->dirty = true;
		}

		if (auto* world = GetScene().GetPhysicsWorld(); world && body)
		{
			world->SetLinearVelocity(body->body, glm::vec3(0.0f));
		}
	}

	// --- FollowCamera -----------------------------------------------------------------

	void FollowCamera::Update(double dt)
	{
		auto& registry = GetScene().GetRegistry();
		const entt::entity target = Engine::ResolveEntity(GetScene(), Target);
		Transform* own = GetTransform();
		const auto* other = registry.valid(target) ? registry.try_get<Transform>(target) : nullptr;

		if (!own || !other)
		{
			return;
		}

		const glm::vec3 wanted = other->GetWorldPosition(registry) + Offset;
		const float part = Lag > 0.0f ? 1.0f - std::exp(-static_cast<float>(dt) / Lag) : 1.0f;
		own->SetPosition(glm::mix(own->GetPosition(), wanted, part));

		if (glm::length(Offset) > 0.01f)
		{
			own->SetRotation(glm::quatLookAt(glm::normalize(-Offset), glm::vec3(0.0f, 1.0f, 0.0f)));
		}
	}

	// --- Gem --------------------------------------------------------------------------

	void Gem::Update(double)
	{
		glm::vec3 marble;
		const Transform* transform = GetTransform();

		if (transform && FindMarble(GetScene(), marble) &&
			glm::distance(marble, transform->GetWorldPosition(GetScene().GetRegistry())) < Reach)
		{
			GetScene().GetCommandBuffer().Destroy(GetEntity());
		}
	}

	// --- Goal -------------------------------------------------------------------------

	int Goal::Init()
	{
		gems = CountGems(GetScene());
		const auto* render = GetScene().GetRenderServices();

		if (render && render->Renderer)
		{
			glow = std::make_shared<RingGlow>();
			render->Renderer->AddFeature(glow);
		}

		status = std::make_unique<Engine::UiPage>(GetScene(), "Assets/Ui/Status.swimprefab");
		return 0;
	}

	void Goal::Update(double dt)
	{
		const int left = CountGems(GetScene());
		seconds += finished ? 0.0 : dt;
		glm::vec3 marble;
		const Transform* transform = GetTransform();

		if (!finished && left == 0 && transform && FindMarble(GetScene(), marble) &&
			glm::distance(marble, transform->GetWorldPosition(GetScene().GetRegistry())) < Reach)
		{
			finished = true;
		}

		if (glow && transform)
		{
			const glm::mat4 world = transform->GetWorldMatrix(GetScene().GetRegistry());
			glow->Next.Center = glm::vec3(world[3]);
			glow->Next.Right = glm::normalize(glm::vec3(world[0])) * Reach * 1.8f;
			glow->Next.Up = glm::normalize(glm::vec3(world[2])) * Reach * 1.8f; // The ring lies in its X and Z.
			glow->Next.Color = GlowColor;
			const float wanted = left == 0 ? 1.0f : 0.0f;
			glow->Next.Strength += (wanted - glow->Next.Strength) * std::min(static_cast<float>(dt) * 3.0f, 1.0f);
		}

		char text[160];

		if (finished)
		{
			std::snprintf(text, sizeof(text), "%s in %.1f s", Message.c_str(), seconds);
		}
		else if (left > 0)
		{
			std::snprintf(text, sizeof(text), "Gems %d / %d", gems - left, gems);
		}
		else
		{
			std::snprintf(text, sizeof(text), "Now to the ring!");
		}

		Show(text);
		status->Update(static_cast<float>(dt));
	}

	void Goal::Show(const std::string& text)
	{
		if (text != shown)
		{
			(*status)->SetText("Line", text);

			if (!std::exchange(shown, text).empty())
			{
				(*status)->Play("Pop");
			}
		}
	}

	int Goal::Exit()
	{
		status.reset();

		if (const auto* render = GetScene().GetRenderServices(); glow && render && render->Renderer)
		{
			render->Renderer->RemoveFeature(glow.get());
		}

		glow.reset();
		return 0;
	}

} // namespace MarbleRun

SWIM_GAME(MarbleRun)
{
	using namespace MarbleRun;
	types.Behavior<Marble>("Marble", { .Tooltip = "The ball: WASD or the arrows push it, Space jumps. Needs a dynamic Rigidbody." })
		.Field("Push", &Marble::Push, { .Tooltip = "How hard the keys push, m/s\xC2\xB2.", .Min = 0.0, .Max = 200.0, .Step = 0.1 })
		.Field("TopSpeed", &Marble::TopSpeed, { .Tooltip = "The keys do not push beyond it, m/s.", .Min = 0.0, .Max = 100.0, .Step = 0.05 })
		.Field("JumpSpeed", &Marble::JumpSpeed, { .Min = 0.0, .Max = 50.0, .Step = 0.05 })
		.Field("FallLimit", &Marble::FallLimit, { .Tooltip = "Below this height it starts again.", .Step = 0.05 });
	types.Behavior<FollowCamera>("FollowCamera", { .Tooltip = "Stays at an offset from an entity and looks at it." })
		.Field("Target", &FollowCamera::Target, { .Tooltip = "Drop an entity from the list here." })
		.Field("Offset", &FollowCamera::Offset, { .Step = 0.02 })
		.Field("Lag", &FollowCamera::Lag, { .Tooltip = "Seconds behind.", .Min = 0.0, .Max = 5.0, .Step = 0.005 });
	types.Behavior<Gem>("Gem", { .Tooltip = "The marble takes it when it comes near." })
		.Field("Reach", &Gem::Reach, { .Tooltip = "Metres.", .Min = 0.0, .Step = 0.01 });
	types.Behavior<Goal>("Goal", { .Tooltip = "Ends the run once every gem is taken." })
		.Field("Reach", &Goal::Reach, { .Tooltip = "Metres.", .Min = 0.0, .Step = 0.01 })
		.Field("Message", &Goal::Message)
		.Field("GlowColor", &Goal::GlowColor, { .Tooltip = "The light around the ring once every gem is taken.", .Min = 0.0, .Step = 0.01 });
}
