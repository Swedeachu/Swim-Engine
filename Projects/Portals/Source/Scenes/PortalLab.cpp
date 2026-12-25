#include "Scenes/PortalLab.h"

#include "Scenes/PortalSceneShared.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Runtime/Spawning.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include <algorithm>
#include <cmath>
#include <iostream>

namespace Portals
{

	using namespace PortalSceneDetail;

	namespace
	{

		bool IsInside(const glm::vec3& p, const glm::vec3& low, const glm::vec3& high)
		{
			return glm::all(glm::greaterThanEqual(p, low)) && glm::all(glm::lessThan(p, high));
		}

		// Everything with a T, in the order the scene file lists it.
		template <typename T> std::vector<entt::entity> FindAll(Engine::Scene& scene)
		{
			std::vector<entt::entity> found;

			for (const entt::entity entity : scene.GetRegistry().view<T, Engine::Transform>())
			{
				found.push_back(entity);
			}

			std::sort(found.begin(), found.end(),
				[&scene](entt::entity a, entt::entity b)
				{
					return scene.GetSerializedEntityId(a).Value < scene.GetSerializedEntityId(b).Value;
				});
			return found;
		}

	} // namespace

	int PortalLab::Init()
	{
		document = GetPlayedScene(GetProjectFiles().get(), "Chamber Start", "Scenes/PortalLab.swimscene");

		if (document && !document->Name.empty())
		{
			title = document->Name;
		}

		return PortalScene::Init();
	}

	int PortalLab::Exit()
	{
		const int result = PortalScene::Exit();
		insert.Stop();
		return result;
	}

	void PortalLab::ApplyLook()
	{
		PortalScene::ApplyLook();

		if (document && GetServices().Types)
		{
			// The sky and the exposure are the scene file's.
			Engine::SceneSpawner(*this, *GetServices().Types, nullptr, true).ApplySettings(document->Settings);
		}
	}

	glm::vec3 PortalLab::GetSpawn() const { return start < starts.size() ? starts[start].Feet : glm::vec3(0.0f); }

	float PortalLab::GetSpawnYaw() const { return start < starts.size() ? starts[start].Yaw : 0.0f; }

	void PortalLab::LoadWorld()
	{
		starts.clear();
		platforms.clear();
		doors.clear();
		plates.clear();
		beacons.clear();
		waters.clear();
		start = 0;
		mechanismTime = 0.0f;
		auto& loader = GetLoader();
		loader.AddCall("Building the chamber",
			[this]
			{
				if (document && GetServices().Types)
				{
					insert.Start(*this, *GetServices().Types, GetProjectFiles(), *document,
						[](const Engine::EntityRecord&)
						{
							return true;
						});
				}
			});
		loader.AddStep("Building the chamber",
			[this]
			{
				insert.Update();
				return insert.IsReady() ? 1.0f : 0.0f;
			});
		loader.AddCall({},
			[this]
			{
				BuildWorld();
			});
	}

	void PortalLab::BuildWorld()
	{
		auto& registry = GetRegistry();
		const auto place = [&](entt::entity entity)
		{
			return registry.get<Engine::Transform>(entity).GetWorldPosition(registry);
		};
		const auto size = [&](entt::entity entity)
		{
			return glm::abs(registry.get<Engine::Transform>(entity).GetWorldScale(registry));
		};

		for (const entt::entity entity : FindAll<ChamberPart>(*this))
		{
			const glm::vec3 half = size(entity) * 0.5f;
			const Part part{ registry.get<ChamberPart>(entity).Kind, place(entity) - half, place(entity) + half,
				registry.get<Engine::Transform>(entity).GetWorldRotation(registry) };
			registry.remove<Engine::MeshRenderer>(entity); // The cube stands for it in the editor.
			AddPart(part);
		}

		for (const entt::entity entity : FindAll<ChamberStart>(*this))
		{
			const auto& is = registry.get<ChamberStart>(entity);
			const glm::vec3 ahead = registry.get<Engine::Transform>(entity).GetWorldRotation(registry) * glm::vec3(0.0f, 0.0f, -1.0f);
			starts.push_back({ place(entity), YawOf(ahead), place(entity) + is.AreaMin, place(entity) + is.AreaMax, is.First });
			start = is.First ? starts.size() - 1 : start;
		}

		for (const entt::entity entity : FindAll<ChamberPlatform>(*this))
		{
			const auto& is = registry.get<ChamberPlatform>(entity);
			platforms.push_back({ entity, place(entity), is.Travel, std::max(is.Seconds, 0.1f) });
			platforms.back().Loop = sounds.AddLoop("platform_loop", Engine::AudioBus::World, 0.0f, place(entity));
		}

		for (const entt::entity entity : FindAll<ChamberDoor>(*this))
		{
			doors.push_back({ entity, registry.get<ChamberDoor>(entity), place(entity) });
		}

		for (const entt::entity entity : FindAll<ChamberPlate>(*this))
		{
			const float radius = size(entity).x * 0.5f;
			plates.push_back({ entity, Engine::ResolveEntity(*this, registry.get<ChamberPlate>(entity).Door), place(entity), radius });
			portals->AddKeepOut(place(entity), { radius, 0.3f, radius });
		}

		for (const entt::entity entity : FindAll<ChamberBeacon>(*this))
		{
			beacons.push_back({ place(entity), registry.get<ChamberBeacon>(entity).Reach });
		}

		for (const entt::entity entity : FindAll<ChamberWater>(*this))
		{
			const glm::vec3 at = place(entity);
			const glm::vec3 half = size(entity) * 0.5f;
			waters.push_back({ { at.x - half.x, at.y - registry.get<ChamberWater>(entity).Depth, at.z - half.z }, { at.x + half.x, at.y, at.z + half.z } });
			sounds.AddLoop("hazard_loop", Engine::AudioBus::Ambient, 0.6f, at, 30.0f);
		}

		for (const entt::entity entity : FindAll<ChamberProp>(*this))
		{
			if (!registry.all_of<Engine::Rigidbody>(entity))
			{
				std::cerr << "[Portals] " << title << ": a Chamber Prop without a Rigidbody stays where it is.\n";
				continue;
			}

			AdoptProp(entity, registry.get<ChamberProp>(entity).Color);
		}
	}

	bool PortalLab::IsPressed(const Plate& plate) const
	{
		const auto on = [&plate](const glm::vec3& p, float reach)
		{
			const glm::vec3 from = p - plate.Center;
			return glm::length(glm::vec2(from.x, from.z)) < plate.Radius && from.y > 0.0f && from.y < reach;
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

		if (player->IsGrounded())
		{
			for (std::size_t i = 0; i < starts.size(); ++i)
			{
				start = IsInside(player->GetCenter(), starts[i].AreaMin, starts[i].AreaMax) ? i : start;
			}
		}

		for (Platform& platform : platforms)
		{
			// It pauses a little at each end.
			auto& transform = registry.get<Engine::Transform>(platform.Entity);
			const float wave = std::clamp(std::cos(mechanismTime * 6.2831853f / platform.Seconds) * 1.25f, -1.0f, 1.0f);
			const glm::vec3 next = platform.From + platform.Travel * (0.5f - wave * 0.5f);
			platform.Velocity = dt > 0.0f ? (next - transform.GetWorldPosition(registry)) / dt : glm::vec3(0.0f);
			transform.SetWorldPosition(registry, next);
		}

		for (Door& door : doors)
		{
			door.Held = false;
		}

		for (Plate& plate : plates)
		{
			const bool pressed = IsPressed(plate);
			const auto door = std::find_if(doors.begin(), doors.end(),
				[&plate](const Door& one)
				{
					return one.Entity == plate.Door;
				});

			if (door != doors.end())
			{
				door->Held = door->Held || pressed;
			}

			if (pressed != plate.Pressed)
			{
				plate.Pressed = pressed;
				sounds.PlayAt(pressed ? "plate_down" : "plate_up", plate.Center);

				if (door != doors.end())
				{
					sounds.PlayAt(pressed ? "door_open" : "door_close", door->Closed);
				}
			}

			auto& transform = registry.get<Engine::Transform>(plate.Entity);
			const float y = plate.Center.y - (pressed ? 0.03f : 0.0f);
			transform.SetWorldPosition(registry,
				{ plate.Center.x, glm::mix(transform.GetWorldPosition(registry).y, y, 1.0f - std::exp(-dt * 14.0f)), plate.Center.z });
		}

		for (Door& door : doors)
		{
			door.Open = std::clamp(door.Open + (door.Held ? dt / door.Is.OpenSeconds : -dt / door.Is.CloseSeconds), 0.0f, 1.0f);
			registry.get<Engine::Transform>(door.Entity)
				.SetWorldPosition(registry, door.Closed + door.Is.Travel * glm::smoothstep(0.0f, 1.0f, door.Open));
			Engine::SetBoxSolid(*this, door.Entity, door.Open < 0.8f); // Not in the wall above, where a rift may lead.
		}

		for (Beacon& beacon : beacons)
		{
			if (!beacon.Reached && glm::distance(player->GetCenter(), beacon.Center) < beacon.Reach)
			{
				beacon.Reached = true;
				sounds.PlayAt("beacon", beacon.Center);
			}
		}
	}

	void PortalLab::UpdateWorldSounds()
	{
		for (const Platform& platform : platforms)
		{
			const float moving = std::min(glm::length(platform.Velocity) / 4.0f, 1.0f);
			sounds.SetLoop(platform.Loop, 0.15f + 0.6f * moving, 0.85f + 0.2f * moving);
			sounds.MoveLoop(platform.Loop, GetRegistry().get<Engine::Transform>(platform.Entity).GetWorldPosition(GetRegistry()));
		}
	}

	bool PortalLab::IsLost(const glm::vec3& p, float radius) const
	{
		const auto water = FindWater(p);
		const bool drowned = water && p.y - radius < *water - 0.2f;
		return drowned || p.y < -40.0f || p.y > 60.0f;
	}

	std::optional<float> PortalLab::FindWater(const glm::vec3& p) const
	{
		constexpr float Above = 5.0f; // What falls in is asked for from here on.

		for (const Water& water : waters)
		{
			if (IsInside(p, water.Min, water.Max + glm::vec3(0.0f, Above, 0.0f)))
			{
				return water.Max.y;
			}
		}

		return std::nullopt;
	}

	void PortalLab::ShowWorld(float)
	{
		insert.Update();

		if (murk)
		{
			for (const Water& water : waters)
			{
				murk->Pools.push_back({ { water.Min.x, water.Min.z }, { water.Max.x, water.Max.z }, water.Max.y });
			}
		}
	}

	glm::vec3 PortalLab::GetGroundVelocity(Engine::BodyHandle ground) const
	{
		for (const Platform& platform : platforms)
		{
			if (const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(platform.Entity); rigidbody && rigidbody->body == ground)
			{
				return platform.Velocity;
			}
		}

		return glm::vec3(0.0f);
	}

} // namespace Portals
