#include "Play/ManCatGame.h"

#include "City/ManCatArt.h"

#include "Engine/Runtime/Spawning.h"

#include "Engine/Components/Transform.h"
#include "Engine/Math/Easing.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <vector>

// The gadgets as things: a model for each (thrown, fired, and held up while aiming), the
// aim itself (the arm raised along the crosshair, a lob's arc traced to where it lands, the
// reticle locking onto a thug). Their models are in Assets/Models/Props.
namespace ManCat
{

	namespace
	{

		constexpr float Pi = 3.14159265f;

	} // namespace

	void ManCatGame::EnsureGadgetArt()
	{
		if (gadgetArtReady)
		{
			return;
		}

		gadgetArtReady = true;
		static constexpr const char* Names[] = { "", "Caterang", "Claw", "Gel", "Zapper", "Ice" };

		for (std::size_t g = 1; g < std::size(Names); ++g)
		{
			if (const Engine::MeshRendererPart* art = GetProp(*this, Names[g]))
			{
				gadgetMeshes[g] = art->Mesh;
				gadgetMaterials[g] = art->MaterialSet;
			}
			else
			{
				gadgetArtReady = false; // Still being read.
			}
		}

		aimMarkMaterial = GetMaterial(*this, "Props/AimMark");
	}

	glm::vec3 ManCatGame::AimRay() const
	{
		return glm::normalize(glm::vec3(-std::sin(cameraYaw) * std::cos(cameraPitch), std::sin(cameraPitch), -std::cos(cameraYaw) * std::cos(cameraPitch)));
	}

	int ManCatGame::AimAt(glm::vec3& point) const
	{
		const glm::vec3 ray = AimRay();
		int target = -1;
		float bestAngle = 0.12f;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			if (!enemies[i].Alive())
			{
				continue;
			}

			const glm::vec3 to = JointWorld(enemies[i], Chest) - cameraEye;
			const float angle = std::acos(std::clamp(glm::dot(glm::normalize(to), ray), -1.0f, 1.0f));

			if (angle < bestAngle && glm::length(to) < 45.0f)
			{
				bestAngle = angle;
				target = int(i);
			}
		}

		point = cameraEye + ray * 40.0f;

		if (target >= 0)
		{
			point = JointWorld(enemies[std::size_t(target)], Chest);
		}
		else if (const auto hit = Raycast(cameraEye, ray, 60.0f))
		{
			point = cameraEye + ray * hit->Distance;
		}

		return target;
	}

	void ManCatGame::UpdateGadgetVisuals(float dt)
	{
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		EnsureGadgetArt();
		auto& registry = GetRegistry();
		const Player& p = player;
		const int slot = int(p.Selected);
		const bool aiming = p.Aiming && p.Mode != PlayerMode::Dead;
		aimTarget = aiming ? AimAt(aimPoint) : -1;

		// The gadget in his hand while he aims (swapped when he picks another).
		if (heldGadget != entt::null && (!registry.valid(heldGadget) || heldKind != slot))
		{
			if (registry.valid(heldGadget))
			{
				DestroyEntity(heldGadget);
			}

			heldGadget = entt::null;
		}

		heldShow += ((aiming ? 1.0f : 0.0f) - heldShow) * std::min(1.0f, dt * (aiming ? 16.0f : 10.0f));

		if (heldGadget == entt::null && heldShow > 0.01f && gadgetMeshes[std::size_t(slot)].IsValid())
		{
			Engine::MeshSpawn spawn;
			spawn.Name = "Held gadget";
			spawn.Mesh = gadgetMeshes[std::size_t(slot)];
			spawn.Material = gadgetMaterials[std::size_t(slot)];
			spawn.Scale = glm::vec3(0.0f);
			spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
			heldGadget = Engine::SpawnMesh(*this, spawn);
			heldKind = slot;
		}

		const glm::vec3 hand = JointWorld(p, HandR);
		glm::vec3 aimDir = glm::normalize(aimPoint - hand + glm::vec3(0.0f, 1e-4f, 0.0f));

		if (heldGadget != entt::null)
		{
			if (auto* transform = registry.try_get<Engine::Transform>(heldGadget))
			{
				const glm::quat face = glm::quatLookAt(aimDir, glm::vec3(0.0f, 1.0f, 0.0f));
				// The caterang is held flat between the fingers, the rest by their grips.
				const float scale = (p.Selected == Gadget::Caterang ? 0.17f : 1.0f) * Engine::Smooth01(heldShow);
				transform->SetPosition(hand + aimDir * 0.05f);
				transform->SetRotation(face);
				transform->SetScale(glm::vec3(scale));
			}
		}

		// The lob's arc (gel, ice) traced in dots to where it lands; a ring where it will hit.
		const bool lob = aiming && (p.Selected == Gadget::Gel || p.Selected == Gadget::Ice);
		const glm::vec3 start = hand + glm::vec3(0.0f, 0.1f, 0.0f);
		const glm::vec3 aim = aimPoint - start;
		const float flight = std::clamp(glm::length(aim) / 16.0f, 0.35f, 1.4f);
		const glm::vec3 velocity = aim / flight + glm::vec3(0.0f, 0.5f * 14.0f * flight, 0.0f);
		aimClock += dt;

		for (std::size_t i = 0; i < arcDots.size(); ++i)
		{
			if (arcDots[i] == entt::null && lob)
			{
				Engine::MeshSpawn spawn;
				spawn.Name = "Aim arc";
				spawn.Mesh = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
				spawn.Material = aimMarkMaterial;
				spawn.Scale = glm::vec3(0.0f);
				spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
				arcDots[i] = Engine::SpawnMesh(*this, spawn);
			}

			if (arcDots[i] == entt::null || !registry.valid(arcDots[i]))
			{
				continue;
			}

			if (auto* transform = registry.try_get<Engine::Transform>(arcDots[i]))
			{
				// Dots drift along the arc, so it reads as a path.
				const float s = std::fmod((float(i) + aimClock * 3.0f) / float(arcDots.size()), 1.0f);
				const float t = s * flight;
				const glm::vec3 at = start + velocity * t + glm::vec3(0.0f, -7.0f * t * t, 0.0f);
				transform->SetPosition(at);
				transform->SetScale(glm::vec3(lob ? 0.05f * (0.6f + 0.4f * std::sin(s * Pi)) : 0.0f));
			}
		}

		if (aimRing == entt::null && aiming)
		{
			Engine::MeshSpawn spawn;
			spawn.Name = "Aim ring";
			spawn.Mesh = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
			spawn.Material = aimMarkMaterial;
			spawn.Scale = glm::vec3(0.0f);
			spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
			aimRing = Engine::SpawnMesh(*this, spawn);
		}

		if (aimRing != entt::null && registry.valid(aimRing))
		{
			if (auto* transform = registry.try_get<Engine::Transform>(aimRing))
			{
				// A flat disc where a lob lands (sized to its blast); nothing for a locked thug
				// (the reticle says that) or the straight shots.
				const float radius = p.Selected == Gadget::Ice ? 2.4f : 1.6f;
				const float pulse = 0.85f + 0.15f * std::sin(aimClock * 8.0f);
				transform->SetPosition(aimPoint + glm::vec3(0.0f, 0.03f, 0.0f));
				transform->SetRotation(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
				transform->SetScale(lob && aimTarget < 0 ? glm::vec3(radius * pulse, 0.015f, radius * pulse) : glm::vec3(0.0f));
			}
		}
	}

} // namespace ManCat
