#include "Behaviors/Motion.h"

#include "Engine/Components/Transform.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneCommandBuffer.h"

#include <cmath>

namespace Sandbox
{

	int Orbit::Init()
	{
		if (const auto* transform = GetTransform())
		{
			center = transform->GetPosition();
		}

		angle = Phase;
		Update(0.0);
		return 0;
	}

	void Orbit::Update(double dt)
	{
		angle += Speed * static_cast<float>(dt);

		if (auto* transform = GetTransform())
		{
			transform->SetPosition(center + glm::vec3(std::cos(angle) * Radius, Rise * std::sin(angle * 2.0f), std::sin(angle) * Radius));
		}
	}

	Lifetime::Lifetime(Engine::Scene* sceneValue, entt::entity owner, float seconds) : Behavior(sceneValue, owner), remaining(seconds)
	{
	}

	void Lifetime::Update(double dt)
	{
		remaining -= static_cast<float>(dt);

		if (remaining <= 0.0f && !queued)
		{
			queued = true;
			scene->GetCommandBuffer().Destroy(entity);
		}
	}

} // namespace Sandbox
