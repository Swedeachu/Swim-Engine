#include "Game/Scenes/PortalLab.h"

#include "Engine/Components/Transform.h"
#include "Game/SandboxContent.h"
#include "Game/Scenes/PortalLabShared.h"

#include <algorithm>
#include <cmath>

namespace Game
{

	using namespace PortalLabDetail;

	namespace
	{

		constexpr float PlatformPeriod = 9.0f;

	} // namespace

	glm::vec3 PortalLab::GetSpawn() const
	{
		return reachedFarSide ? FarSpawn : NearSpawn;
	}

	void PortalLab::LoadWorld()
	{
		GetLoader().AddCall("Building the lab",
			[this]
			{
				BuildWorld();
			});
	}

	void PortalLab::BuildWorld()
	{
		mechanismTime = doorOpen = 0.0f;
		platformVelocity = glm::vec3(0.0f);
		finished = reachedFarSide = platePressed = false;
		BuildLevel();
		BuildLights();
		BuildMechanisms();
		BuildProps();
		sounds.AddLoop("hazard_loop", Engine::AudioBus::Ambient, 0.6f, glm::vec3(-5.0f, HazardY, 2.0f), 30.0f);
		platformLoop = sounds.AddLoop("platform_loop", Engine::AudioBus::World, 0.0f, glm::vec3(PlatformX, 0.0f, GapMaxZ));
	}

	bool PortalLab::IsPlatePressed() const
	{
		const auto on = [](const glm::vec3& p, float reach)
		{
			return glm::length(glm::vec2(p.x - PlateCenter.x, p.z - PlateCenter.z)) < PlateRadius && p.y > 0.0f && p.y < reach;
		};

		if (player->IsGrounded() && on(player->GetFeet() + glm::vec3(0.0f, 0.1f, 0.0f), 0.4f))
		{
			return true;
		}

		const auto* world = GetPhysicsWorld();

		return world &&
			std::any_of(props.begin(), props.end(),
				[&](const Prop& prop)
				{
					const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
					Engine::PhysicsPose pose;
					return prop.Entity != player->GetHeld() && rigidbody && world->GetBodyPose(rigidbody->body, pose) &&
						on(pose.Position, 0.8f);
				});
	}

	void PortalLab::UpdateWorld(float dt)
	{
		auto& registry = GetRegistry();
		mechanismTime += dt;
		reachedFarSide = reachedFarSide || (player->IsGrounded() && player->GetCenter().z < GapMinZ - 1.0f);

		// The platform pauses a little at each end.
		auto& platformTransform = registry.get<Engine::Transform>(platform);
		const float wave = std::clamp(std::cos(mechanismTime * 6.2831853f / PlatformPeriod) * 1.25f, -1.0f, 1.0f);
		const float nearZ = GapMaxZ - PlatformHalf.z;
		const float farZ = GapMinZ + PlatformHalf.z;
		const glm::vec3 next(PlatformX, -PlatformHalf.y, glm::mix(farZ, nearZ, wave * 0.5f + 0.5f));
		platformVelocity = dt > 0.0f ? (next - platformTransform.GetPosition()) / dt : glm::vec3(0.0f);
		platformTransform.SetPosition(next);

		const bool pressed = IsPlatePressed();

		if (pressed != platePressed)
		{
			platePressed = pressed;
			sounds.PlayAt(pressed ? "plate_down" : "plate_up", PlateCenter);
			sounds.PlayAt(pressed ? "door_open" : "door_close", DoorClosed);
		}

		doorOpen = std::clamp(doorOpen + (pressed ? 1.4f : -0.7f) * dt, 0.0f, 1.0f);
		registry.get<Engine::Transform>(door).SetPosition(
			DoorClosed + glm::vec3(0.0f, DoorTravel * glm::smoothstep(0.0f, 1.0f, doorOpen), 0.0f));
		SetBoxSolid(*this, door, doorOpen < 0.8f); // Not in the wall above, where a rift may lead.
		auto& plateTransform = registry.get<Engine::Transform>(plate);
		const float plateY = pressed ? -0.03f : 0.0f;
		plateTransform.SetPosition(
			{ PlateCenter.x, glm::mix(plateTransform.GetPosition().y, plateY, 1.0f - std::exp(-dt * 14.0f)), PlateCenter.z });

		if (!finished && glm::distance(player->GetCenter(), BeaconCenter) < 1.4f)
		{
			finished = true;
			sounds.PlayAt("beacon", BeaconCenter);
		}
	}

	void PortalLab::UpdateWorldSounds()
	{
		const float moving = std::min(glm::length(platformVelocity) / 4.0f, 1.0f);
		sounds.SetLoop(platformLoop, 0.15f + 0.6f * moving, 0.85f + 0.2f * moving);
		sounds.MoveLoop(platformLoop, GetRegistry().get<Engine::Transform>(platform).GetPosition());
	}

	bool PortalLab::IsLost(const glm::vec3& p, float radius) const
	{
		const auto water = FindWater(p);
		const bool inHazard = water && p.y - radius < *water - 0.2f;
		return inHazard || p.y < -40.0f || p.y > 60.0f;
	}

	std::optional<float> PortalLab::FindWater(const glm::vec3& p) const
	{
		return p.x < HazardMaxX && p.z > GapMinZ && p.z < GapMaxZ && p.y < 0.0f ? std::optional<float>(HazardY) : std::nullopt;
	}

	void PortalLab::ShowWorld(float dt)
	{
		(void)dt;

		if (murk)
		{
			murk->Pools.push_back({ { -16.0f, GapMinZ }, { HazardMaxX, GapMaxZ }, HazardY });
		}
	}

	glm::vec3 PortalLab::GetGroundVelocity(Engine::BodyHandle ground) const
	{
		const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(platform);
		return rigidbody && rigidbody->body == ground ? platformVelocity : glm::vec3(0.0f);
	}

} // namespace Game
