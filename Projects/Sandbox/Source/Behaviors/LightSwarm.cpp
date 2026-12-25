#include "Behaviors/LightSwarm.h"

#include "Engine/Components/Transform.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <cmath>

#include "Engine/Components/Light.h"
#include "Engine/Runtime/Spawning.h"
#include "SandboxTags.h"

#include <array>
#include <string>

namespace Sandbox
{

	int LightSwarm::Init()
	{
		Swarm.BoxMax = glm::max(Swarm.BoxMin, Swarm.BoxMax);
		Swarm.MaxSpeed = std::max(Swarm.MinSpeed, Swarm.MaxSpeed);
		random.seed(Swarm.Seed);

		// Saturated colours around the hue wheel, one emissive orb material per hue bucket.
		constexpr std::uint32_t HueBuckets = 16;
		std::array<std::uint32_t, HueBuckets> orbMaterials{};
		std::array<glm::vec3, HueBuckets> hues{};

		for (std::uint32_t h = 0; h < HueBuckets; ++h)
		{
			const float hue = static_cast<float>(h) / static_cast<float>(HueBuckets);
			const glm::vec3 rgb = glm::clamp(
				glm::abs(glm::fract(glm::vec3(hue) + glm::vec3(1.0f, 2.0f / 3.0f, 1.0f / 3.0f)) * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
			hues[h] = glm::mix(glm::vec3(1.0f), rgb, 0.85f); // Mostly saturated, a touch of white.
			orbMaterials[h] = Material(*scene, "Swarm orb " + std::to_string(h), hues[h], 0.0f, 0.4f, hues[h] * 14.0f);
		}

		std::mt19937 colors(0xC0FFEEu);
		std::uniform_int_distribution<std::uint32_t> pick(0, HueBuckets - 1);
		std::uniform_real_distribution<float> unit(0.0f, 1.0f);

		for (std::uint32_t i = 0; i < Count; ++i)
		{
			const std::uint32_t h = pick(colors);
			const glm::vec3 start = Swarm.BoxMin + glm::vec3(unit(colors), unit(colors), unit(colors)) * (Swarm.BoxMax - Swarm.BoxMin);
			const entt::entity light = Engine::SpawnMesh(*scene,
				{ "Swarm light " + std::to_string(i + 1), Shape(*scene, Engine::BuiltinMesh::Sphere), orbMaterials[h], start,
					glm::vec3(0.09f), glm::quat(1, 0, 0, 0), Swim::Render::RenderObjectFlags::Visible,
					{ Tags::SwarmLight, Engine::Tags::Light } });
			Engine::Light point;
			point.Kind = Engine::LightKind::Point;
			point.Color = hues[h];
			// Compact ranges keep each cluster's light list short (and the frame fast)
			// while the pools of colour still overlap.
			point.Intensity = 6.0f + 4.0f * unit(colors);
			point.Range = 2.8f + 1.4f * unit(colors);
			scene->AddComponent<Engine::Light>(light, point);
			Add(light);
		}

		return 0;
	}

	glm::vec3 LightSwarm::RandomPoint()
	{
		std::uniform_real_distribution<float> unit(0.0f, 1.0f);
		const glm::vec3 t(unit(random), unit(random), unit(random));
		return Swarm.BoxMin + t * (Swarm.BoxMax - Swarm.BoxMin);
	}

	void LightSwarm::Add(entt::entity member)
	{
		std::uniform_real_distribution<float> speed(Swarm.MinSpeed, Swarm.MaxSpeed);
		std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
		Member entry;
		entry.Entity = member;
		entry.Target = RandomPoint();
		entry.Speed = speed(random);
		entry.Velocity = glm::vec3(unit(random), unit(random), unit(random)) * entry.Speed * 0.5f;

		if (auto* transform = scene->GetRegistry().try_get<Engine::Transform>(member))
		{
			transform->SetPosition(glm::clamp(transform->GetPosition(), Swarm.BoxMin, Swarm.BoxMax));
		}

		members.push_back(entry);
	}

	glm::vec3 LightSwarm::Step(
		const Settings& settings, glm::vec3 position, glm::vec3& velocity, const glm::vec3& target, float speed, float dt)
	{
		const glm::vec3 toTarget = target - position;
		const float distance = glm::length(toTarget);
		// Slow down on arrival so members glide instead of overshooting.
		const float arrive = std::clamp(distance / std::max(settings.ArriveRadius * 2.0f, 1e-3f), 0.35f, 1.0f);
		const glm::vec3 desired = distance > 1e-5f ? toTarget / distance * speed * arrive : glm::vec3(0.0f);
		const float blend = 1.0f - std::exp(-settings.Steering * dt);
		velocity += (desired - velocity) * blend;
		position += velocity * dt;
		// Stay inside the box (bounce off its faces).
		for (int axis = 0; axis < 3; ++axis)
		{
			if (position[axis] < settings.BoxMin[axis])
			{
				position[axis] = settings.BoxMin[axis];
				velocity[axis] = std::abs(velocity[axis]);
			}
			else if (position[axis] > settings.BoxMax[axis])
			{
				position[axis] = settings.BoxMax[axis];
				velocity[axis] = -std::abs(velocity[axis]);
			}
		}

		return position;
	}

	void LightSwarm::Update(double dt)
	{
		if (dt <= 0.0)
		{
			return;
		}

		const float step = static_cast<float>(std::min(dt, 0.1));
		auto& registry = scene->GetRegistry();

		for (auto& member : members)
		{
			auto* transform = registry.valid(member.Entity) ? registry.try_get<Engine::Transform>(member.Entity) : nullptr;

			if (!transform)
			{
				continue;
			}

			const glm::vec3 position = Step(Swarm, transform->GetPosition(), member.Velocity, member.Target, member.Speed, step);
			transform->SetPosition(position);

			if (glm::length(member.Target - position) < Swarm.ArriveRadius)
			{
				member.Target = RandomPoint();
			}
		}
	}

} // namespace Sandbox
