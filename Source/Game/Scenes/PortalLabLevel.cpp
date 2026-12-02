#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Game/Behaviors/Motion.h"
#include "Game/SandboxContent.h"
#include "Game/Scenes/PortalLab.h"
#include "Game/Scenes/PortalLabShared.h"

#include <vector>

namespace Game
{

	using namespace PortalLabDetail;

	namespace
	{

		// A floor or ceiling over both sides of the gap, with a ceramic field on each.
		void AddDeck(std::vector<Part>& parts, float bottom, float top)
		{
			const auto add = [&](PartKind kind, float x0, float z0, float x1, float z1)
			{
				parts.push_back({ kind, { x0, bottom, z0 }, { x1, top, z1 } });
			};
			add(PartKind::Stone, -18, 8, 18, 10);
			add(PartKind::Stone, -18, 28, 18, 32);
			add(PartKind::Stone, -18, 10, -6, 28);
			add(PartKind::Stone, 6, 10, 18, 28);
			add(PartKind::Ceramic, -6, 10, 6, 28);
			add(PartKind::Stone, -18, -8, 18, -4);
			add(PartKind::Stone, -18, -32, 18, -20);
			add(PartKind::Stone, -18, -20, -6, -8);
			add(PartKind::Stone, 6, -20, 18, -8);
			add(PartKind::Ceramic, -6, -20, 6, -8);
		}

		std::vector<Part> MakeLevel()
		{
			using enum PartKind;
			std::vector<Part> parts;
			// Deep floors: their sides are the walls of the gap.
			AddDeck(parts, -16.0f, 0.0f);
			AddDeck(parts, 14.0f, 16.0f);
			parts.push_back({ Stone, { -18, 14, -4 }, { 18, 16, 8 } });

			// The side walls, in columns: what the lower and upper part of each is made of.
			struct Column
			{
				float Z0, Z1;
				PartKind LeftLower, LeftUpper, RightLower, RightUpper;
			};

			for (const Column& c : { Column{ -30, -24, Stone, Stone, Ceramic, Stone }, Column{ -24, -18, Stone, Ceramic, Stone, Stone },
					 Column{ -18, -12, Ceramic, Stone, Stone, Ceramic }, Column{ -12, -4, Stone, Stone, Ceramic, Stone },
					 Column{ -4, 8, Stone, Ceramic, Stone, Ceramic }, Column{ 8, 14, Ceramic, Stone, Stone, Stone },
					 Column{ 14, 20, Stone, Ceramic, Ceramic, Stone }, Column{ 20, 26, Ceramic, Stone, Stone, Ceramic },
					 Column{ 26, 30, Stone, Stone, Stone, Stone } })
			{
				parts.push_back({ c.LeftLower, { -18, 0, c.Z0 }, { -16, 6, c.Z1 } });
				parts.push_back({ c.LeftUpper, { -18, 6, c.Z0 }, { -16, 14, c.Z1 } });
				parts.push_back({ c.RightLower, { 16, 0, c.Z0 }, { 18, 6, c.Z1 } });
				parts.push_back({ c.RightUpper, { 16, 6, c.Z0 }, { 18, 14, c.Z1 } });
			}

			for (const float z : { -32.0f, 30.0f })
			{
				parts.push_back({ Stone, { -18, 0, z }, { -6, 14, z + 2 } });
				parts.push_back({ Stone, { 6, 0, z }, { 18, 14, z + 2 } });
				parts.push_back({ Ceramic, { -6, 0, z }, { 6, 6, z + 2 } });
				parts.push_back({ Ceramic, { -6, 6, z }, { 6, 14, z + 2 } });
			}

			// The gap: outer walls, the bed of the water, and the drop shaft with its ceramic bottom.
			parts.push_back({ Stone, { -18, -18, GapMinZ }, { -16, 0, GapMaxZ } });
			parts.push_back({ Stone, { 16, -18, GapMinZ }, { 18, 0, GapMaxZ } });
			parts.push_back({ Stone, { -16, -16, GapMinZ }, { HazardMaxX, HazardY - 2.0f, GapMaxZ } });
			parts.push_back({ Metal, { HazardMaxX, -16, GapMinZ }, { 7.5f, -0.5f, GapMaxZ } });
			parts.push_back({ Ceramic, { 7.5f, -18, GapMinZ }, { 16, -14, GapMaxZ } });

			// The tall slab over the near edge of the shaft, and the gallery across from it.
			parts.push_back({ Ceramic, { 9, 4, 9 }, { 15, 12, 11 } });
			parts.push_back({ Metal, { 9, 0, 9.5f }, { 10, 4, 10.5f } });
			parts.push_back({ Metal, { 14, 0, 9.5f }, { 15, 4, 10.5f } });
			parts.push_back({ Metal, { 9, 3, -14 }, { 16, 4, -4 } });

			// The high ledge, and the wall with the door.
			parts.push_back({ Stone, { -16, 0, -30 }, { -9, 6, -18 } });
			parts.push_back({ Stone, { -9, 0, -24 }, { -2, 14, -22 } });
			parts.push_back({ Stone, { 2, 0, -24 }, { 16, 14, -22 } });
			parts.push_back({ Metal, { -2, 4, -24 }, { 2, 14, -22 } });

			// Something to climb and to stack things on.
			parts.push_back({ Metal, { -15, 0, 22 }, { -11, 0.7f, 28 } });
			parts.push_back({ Metal, { -15, 0.7f, 24 }, { -11, 1.4f, 28 } });

			// Light lines.
			for (const float x : { -16.0f, 15.95f })
			{
				parts.push_back({ Glow, { x, 5.97f, -30 }, { x + 0.05f, 6.03f, 30 } });
			}

			for (const float z : { GapMinZ - 0.12f, GapMaxZ + 0.04f })
			{
				parts.push_back({ Glow, { -16, 0.0f, z }, { 16, 0.015f, z + 0.08f } });
			}

			for (const float z : { 24.0f, 14.0f, 2.0f, -10.0f, -18.0f })
			{
				for (const float x : { -9.0f, 7.0f })
				{
					parts.push_back({ Glow, { x, 13.94f, z - 0.2f }, { x + 2.0f, 14.0f, z + 0.2f } });
				}
			}

			return parts;
		}

	} // namespace

	void PortalLab::BuildLevel()
	{
		for (const Part& part : MakeLevel())
		{
			AddPart(part);
		}
	}

	void PortalLab::BuildLights()
	{
		const glm::vec3 warm(1.0f, 0.93f, 0.82f);
		const glm::vec3 cool(0.72f, 0.84f, 1.0f);
		const glm::vec3 down(0.0f, -1.0f, 0.0f);

		// Local shadowed lights only: the views through rifts share their shadow maps.
		for (const float z : { 22.0f, 2.0f, -13.0f })
		{
			for (const float x : { -8.0f, 8.0f })
			{
				AddLight(Engine::LightKind::Spot, { x, 13.6f, z }, { -x * 0.02f, -1.0f, 0.0f }, warm, 850.0f, 34.0f, true);
			}
		}

		AddLight(Engine::LightKind::Spot, { 3.0f, 13.6f, -27.0f }, down, cool, 700.0f, 30.0f, true);

		for (const glm::vec3& position :
			{ glm::vec3(0, 8, 20), glm::vec3(0, 8, -12), glm::vec3(-11, 10, -24), glm::vec3(12, -7, 2), glm::vec3(0, 5, 2) })
		{
			AddLight(Engine::LightKind::Point, position, down, cool, 140.0f, 28.0f, false);
		}

		AddLight(Engine::LightKind::Point, { -10.0f, -3.4f, 2.0f }, down, { 1.0f, 0.6f, 0.15f }, 60.0f, 12.0f, false);
		AddLight(Engine::LightKind::Point, { 0.0f, -3.4f, 2.0f }, down, { 1.0f, 0.6f, 0.15f }, 60.0f, 12.0f, false);
		AddLight(Engine::LightKind::Point, BeaconCenter, down, { 1.0f, 0.8f, 0.35f }, 25.0f, 8.0f, false);
	}

	void PortalLab::BuildMechanisms()
	{
		platform = SpawnMesh(*this,
			{ "Platform", GetMesh(Engine::BuiltinMesh::Cube), GetMaterial("Lab platform", glm::vec3(0.3f, 0.5f, 0.8f), 0.9f, 0.3f),
				{ PlatformX, -PlatformHalf.y, GapMaxZ - PlatformHalf.z }, PlatformHalf * 2.0f });
		AddBoxBody(*this, platform, Engine::RigidbodyType::Kinematic, glm::vec3(0.5f));
		door = SpawnMesh(*this,
			{ "Door", GetMesh(Engine::BuiltinMesh::Cube), GetMaterial("Lab door", glm::vec3(0.85f, 0.62f, 0.2f), 1.0f, 0.35f), DoorClosed,
				DoorHalf * 2.0f });
		AddBoxBody(*this, door, Engine::RigidbodyType::Kinematic, glm::vec3(0.5f));
		plate = SpawnMesh(*this,
			{ "Plate", GetMesh(Engine::BuiltinMesh::Cylinder),
				GetMaterial("Lab plate", glm::vec3(0.3f, 0.2f, 0.05f), 0.0f, 0.4f, glm::vec3(1.6f, 0.9f, 0.2f)), PlateCenter,
				{ PlateRadius * 2.0f, 0.12f, PlateRadius * 2.0f } });
		portals->AddKeepOut(PlateCenter, { PlateRadius, 0.3f, PlateRadius });
		beacon = SpawnMesh(*this,
			{ "Beacon", GetMesh(Engine::BuiltinMesh::Torus),
				GetMaterial("Lab beacon", glm::vec3(0.1f), 0.0f, 0.3f, glm::vec3(6.0f, 4.2f, 1.4f)), BeaconCenter, glm::vec3(1.3f) });
		EmplaceBehavior<Spin>(beacon, glm::vec3(0.4f, 1.0f, 0.2f), 70.0f);
	}

	void PortalLab::BuildProps()
	{
		// The one the plate is meant for waits on the gallery.
		AddProp("Weight", false, { 13.0f, 4.6f, -11.0f }, glm::vec3(0.85f), 30.0f);

		for (int row = 0; row < 3; ++row)
		{
			for (int i = 0; i < 3 - row; ++i)
			{
				AddProp("Block", false, { 9.0f + 0.75f * (float(i) + 0.5f * float(row)), 0.36f + 0.71f * float(row), 20.0f },
					glm::vec3(0.7f), 12.0f);
			}
		}

		for (int i = 0; i < 4; ++i)
		{
			AddProp("Ball", true, { -13.5f + 0.9f * float(i), 2.2f, 26.5f }, glm::vec3(0.6f), 8.0f);
		}

		AddProp("Ball", true, { 4.0f, 0.5f, 14.0f }, glm::vec3(0.9f), 14.0f);
	}

} // namespace Game
