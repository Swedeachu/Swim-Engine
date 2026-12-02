#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Game/SandboxContent.h"
#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalEndlessShared.h"
#include "Game/Scenes/PortalSceneShared.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

// What is in the chambers: devices and jobs, the rooms behind their windows, lights, and what
// their biome adds. Nothing that is only there for its looks can be bumped into: flights were
// worked out without it.
namespace Game
{

	using namespace PortalEndlessDetail;
	using namespace PortalSceneDetail;

	namespace
	{

		using Kind = Arena::DeviceKind;
		using JobKind = Arena::JobKind;
		using Biome = Arena::Biome;

		namespace Shapes = Engine::ProceduralMeshes;

		constexpr float CellSize = Arena::CellSize;
		constexpr glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
		constexpr float CoverOut = 0.003f; // Of the wall. Trails are further out.
		constexpr glm::vec3 LeafColor{ 0.08f, 0.26f, 0.06f };
		constexpr glm::vec3 WoodColor{ 0.3f, 0.17f, 0.08f };

		// A bush about half a metre tall.
		Engine::MeshLibrary::MeshHandle BushMesh(Engine::RenderServices& render)
		{
			if (const auto found = render.Meshes->Find("Portals/Bush"); found.IsValid())
			{
				return found;
			}

			Shapes::MeshData data;

			for (int i = 0; i < 46; ++i)
			{
				const float lean = 0.15f + 1.15f * float(i) / 46.0f;
				const float length = 0.28f + 0.1f * float(i % 3);
				const glm::mat3 turn =
					glm::mat3_cast(glm::angleAxis(2.4f * float(i), Up) * glm::angleAxis(lean, glm::vec3(1.0f, 0.0f, 0.0f)));
				AppendMesh(data, Shapes::MakeBox({ 0.035f, length, 0.004f }), turn * glm::vec3(0.0f, length, 0.0f), turn);
			}

			return render.Meshes->Register("Portals/Bush", data);
		}

	} // namespace

	std::optional<std::uint32_t> PortalEndless::PaneMaterial(const Chamber& chamber, PartKind kind) const
	{
		if (!HasRenderer() || (kind != PartKind::Ceramic && kind != PartKind::Stone))
		{
			return std::nullopt;
		}

		const BiomeLook& look = LookOf(chamber.Plan.Style);
		return MakePaneMaterial(*GetRenderServices(), kind, kind == PartKind::Ceramic ? look.White : look.Dark);
	}

	// --- Devices and jobs ---

	void PortalEndless::BuildDevices(Chamber& chamber)
	{
		const Arena& arena = chamber.Plan;

		for (int z = 0; z < arena.Depth; ++z)
		{
			for (int x = 0; x < arena.Width; ++x)
			{
				if (const glm::ivec2 c(x, z); arena.IsOpen(c) && arena.At(c).Slant != Arena::None)
				{
					BuildSlant(chamber, c, arena.At(c).Slant);
				}
			}
		}

		const auto addPools = [&](const glm::vec3& from, const glm::vec3& to, Engine::GelKind kind)
		{
			const int count = std::max(static_cast<int>(std::ceil(glm::distance(from, to) / 0.8f)), 1);

			for (int i = 0; i <= count; ++i)
			{
				chamber.Pools.push_back({ At(chamber, glm::mix(from, to, float(i) / float(count)) + Up * 0.05f), kind });
			}
		};

		for (const Arena::Device& device : arena.Devices)
		{
			const glm::vec3 from = FromArena(chamber, device.From);
			const glm::vec3 to = FromArena(chamber, device.To);
			const glm::vec3 along = Arena::Along(device.Way);
			const glm::vec3 across = glm::abs(glm::vec3(along.z, 0.0f, along.x));

			switch (device.Kind)
			{
			case Kind::Pad:
				AddPad(chamber, from, 1.2f, to);
				break;
			case Kind::RedPool:
				addPools(from - across * 0.9f, from + across * 0.9f, Gel::Bounce);
				addPools(from - along * 0.9f, from + along * 0.9f, Gel::Bounce);
				break;
			case Kind::GreenRun:
			case Kind::LeapRun:
			{
				const glm::vec3 end = device.Kind == Kind::LeapRun ? to - along * CellSize : to;

				for (const float side : { -0.7f, 0.7f })
				{
					addPools(from + across * side, end + across * side, Gel::Speed);

					if (device.Kind == Kind::LeapRun)
					{
						addPools(end + along + across * side, to + across * side, Gel::Bounce);
					}
				}

				break;
			}
			case Kind::GelSource:
				AddGelSource(chamber, from, float(arena.At(device.Cell).Ceiling), device.Green ? Gel::Speed : Gel::Bounce,
					device.Needs);
				break;
			case Kind::Stream:
				AddBeam(chamber, BeamKind::Stream, from, along, device.Needs);
				break;
			case Kind::Bridge:
				AddBeam(chamber, BeamKind::Bridge, from + Up * BridgeLevel, along, device.Needs);
				break;
			case Kind::Platform:
				AddPlatform(chamber, from + Up * BridgeLevel, to + Up * BridgeLevel, device.Needs);
				break;
			case Kind::Walkway:
				AddWalkway(chamber, from, to, device.Needs);
				break;
			case Kind::Updraft:
				AddUpdraft(chamber, from, 1.5f, device.To.y - device.From.y, device.Needs);
				break;
			case Kind::Vent:
				AddVent(chamber, device);
				break;
			default:
				break;
			}
		}

		chamber.Finishing.push_back(
			[this, &chamber]()
			{
				for (const Pool& pool : chamber.Pools)
				{
					gel->Splat(pool.Position, pool.Kind, 1.15f, 1.0f);
				}
			});

		for (const glm::ivec2& cell : arena.Dispensers)
		{
			const glm::vec3 foot = FromArena(chamber, arena.Middle(cell));
			AddDispenser(chamber, foot + Up * DispenserHeight, float(arena.At(cell).Ceiling), foot + glm::vec3(1.6f, 0.0f, -1.6f), 0u);
		}

		// Something to play with, here and there: cubes where one comes in, so they are no way
		// around carrying one, and then toys anywhere.
		const bool pocket = arena.Idea != Arena::Puzzle::None;
		const int cubes = pocket ? 1 : 2;
		const int apart = pocket ? 0 : 1;
		const int start = arena.RegionOf(arena.Entry.Cell);
		std::vector<glm::ivec2> used;

		for (int left = cubes + (pocket ? 2 : 3 + arena.Size), tries = 0; left > 0 && tries < 160; ++tries)
		{
			const glm::ivec2 cell(int(chamber.Random() % std::uint32_t(arena.Width)), int(chamber.Random() % std::uint32_t(arena.Depth)));

			// Nothing is near it.
			const bool cube = tries < 80 && int(used.size()) < cubes;
			bool isFree = arena.IsGround(cell) && (!cube || arena.RegionOf(cell) == start)
				&& std::find(used.begin(), used.end(), cell) == used.end();

			for (int dz = -apart; dz <= apart; ++dz)
			{
				for (int dx = -apart; dx <= apart; ++dx)
				{
					const glm::ivec2 near = cell + glm::ivec2(dx, dz);
					isFree = isFree && near != arena.Entry.Cell && near != arena.Exit.Cell
						&& !(arena.IsOpen(near) && (arena.At(near).Taken || arena.At(near).Slant != Arena::None));
				}
			}

			if (isFree)
			{
				AddToy(chamber, FromArena(chamber, arena.Middle(cell)) + glm::vec3(1.2f, 0.0f, -1.2f), cube);
				used.push_back(cell);
				--left;
			}
		}
	}

	void PortalEndless::BuildSlant(Chamber& chamber, const glm::ivec2& cell, int way)
	{
		constexpr float Thick = 0.15f;
		constexpr int Steps = 8;
		const glm::vec3 foot = FromArena(chamber, chamber.Plan.Middle(cell));
		const glm::vec3 along = Arena::Along(way);
		const glm::vec3 across = glm::abs(glm::vec3(along.z, 0.0f, along.x));
		const glm::vec3 normal = Arena::SlantNormal(way);
		const glm::vec3 slope = glm::normalize(along * CellSize + Up * Arena::SlantHeight);
		const float half = 0.5f * glm::length(glm::vec2(CellSize, Arena::SlantHeight));
		TurnedBlock(chamber, PartKind::Ceramic, foot + Up * (Arena::SlantHeight * 0.5f) - normal * Thick,
			{ CellSize * 0.5f - 0.02f, half - 0.12f, Thick }, across, slope);

		// What it stands on.
		for (int i = 0; i < Steps; ++i)
		{
			const float from = -CellSize * 0.5f + CellSize * float(i) / float(Steps);
			const float height = Arena::SlantHeight * float(i) / float(Steps) - Thick * 2.0f / normal.y;

			if (height > 0.05f)
			{
				WayBlock(chamber, PartKind::Stone, foot, way, { from, -0.05f, -CellSize * 0.5f + 0.08f },
					{ from + CellSize / float(Steps), height, CellSize * 0.5f - 0.08f });
			}
		}
	}

	void PortalEndless::BuildJobs(Chamber& chamber)
	{
		const Arena& arena = chamber.Plan;

		for (std::size_t i = 0; i < arena.Jobs.size(); ++i)
		{
			const Arena::Job& job = arena.Jobs[i];
			const glm::vec3 position = FromArena(chamber, job.Position);

			switch (job.Kind)
			{
			case JobKind::Button:
				AddButton(chamber, position, i, None, SignalColor(i));
				break;
			case JobKind::Plate:
				AddPlate(chamber, position, i);
				break;
			case JobKind::Basket:
				AddBasket(chamber, position, i);
				break;
			case JobKind::Ray:
				AddBeam(chamber, BeamKind::Ray, FromArena(chamber, job.Source) + job.SourceNormal * 0.02f, job.SourceNormal, 0u);
				AddReceiver(chamber, position, job.Normal, i);
				break;
			case JobKind::Sentries:
			{
				Squad squad;
				squad.Source = i;

				for (std::size_t k = 0; k < job.Points.size(); ++k)
				{
					squad.Sentries.push_back(chamber.Sentries.size());
					AddSentry(chamber, FromArena(chamber, job.Points[k]), job.Facings[k], i);
				}

				chamber.Squads.push_back(std::move(squad));
				break;
			}
			default:
				break;
			}
		}
	}

	// --- Looks ---

	void PortalEndless::BuildRoom(Chamber& chamber, const glm::vec3& middle, int way)
	{
		const BiomeLook& look = LookOf(chamber.Plan.Style);
		const glm::vec3 from = middle - Arena::Along(way) * (CellSize * 0.5f) - Up * 2.0f;
		const glm::vec3 across = glm::abs(glm::vec3(Arena::Along(way).z, 0.0f, Arena::Along(way).x));
		const auto draw = [&](std::uint32_t material, const glm::vec3& min, const glm::vec3& max)
		{
			WayBlock(chamber, PartKind::Glow, from, way, min, max, material);
		};
		const auto at = [&](float along, float up, float aside)
		{
			return from + Arena::Along(way) * along + Up * up + across * aside;
		};

		// The room, behind a pane in a frame.
		const std::uint32_t wall = GetMaterial("Room wall", glm::vec3(0.42f, 0.44f, 0.47f), 0.0f, 0.8f);
		draw(GetMaterial("Room floor", glm::vec3(0.07f, 0.085f, 0.11f), 0.0f, 0.95f), { 0.5f, -0.3f, -2.2f }, { 4.0f, 0.0f, 2.2f });
		draw(wall, { 0.5f, 4.0f, -2.2f }, { 4.0f, 4.3f, 2.2f });
		draw(wall, { 4.0f, -0.3f, -2.2f }, { 4.2f, 4.3f, 2.2f });
		draw(wall, { 0.5f, 0.0f, -2.2f }, { 4.0f, 4.0f, -2.0f });
		draw(wall, { 0.5f, 0.0f, 2.0f }, { 4.0f, 4.0f, 2.2f });
		draw(Glow(look.Lamp, 5.0f), { 1.6f, 3.93f, -1.3f }, { 2.6f, 3.99f, 1.3f });
		std::optional<std::uint32_t> glass;

		if (HasRenderer())
		{
			glass = Material(*GetRenderServices()->Materials, "Room glass", glm::vec3(0.5f, 0.65f, 0.72f), 0.0f, 0.04f,
				glm::vec3(0.0f), Engine::MaterialBlend::Transparent, 0.1f);
		}

		WayBlock(chamber, PartKind::Metal, from, way, { 0.2f, 0.02f, -1.98f }, { 0.26f, 3.98f, 1.98f }, glass);

		for (const float side : { -1.92f, 0.0f, 1.92f })
		{
			draw(Steel(), { -0.04f, 0.0f, side - 0.07f }, { 0.4f, 4.0f, side + 0.07f });
		}

		for (const float edge : { 0.06f, 3.94f })
		{
			draw(Steel(), { -0.03f, edge - 0.08f, -1.99f }, { 0.39f, edge + 0.08f, 1.99f });
		}

		PlaceLight(chamber, Engine::LightKind::Point, at(2.1f, 3.2f, 0.0f), look.Lamp, 22.0f, 7.5f, false);

		const std::uint32_t wood = GetMaterial("Room wood", WoodColor, 0.0f, 0.55f);
		const std::uint32_t plastic = GetMaterial("Room plastic", glm::vec3(0.05f, 0.055f, 0.065f), 0.1f, 0.5f);
		const auto addChair = [&](float along, float aside)
		{
			draw(plastic, { along - 0.24f, 0.42f, aside - 0.24f }, { along + 0.24f, 0.5f, aside + 0.24f });
			draw(plastic, { along + 0.18f, 0.55f, aside - 0.22f }, { along + 0.24f, 1.15f, aside + 0.22f });
			draw(Steel(), { along - 0.03f, 0.0f, aside - 0.03f }, { along + 0.03f, 0.42f, aside + 0.03f });
		};

		switch (chamber.Random() % 5u)
		{
		case 0: // An office.
			for (const float side : { -1.0f, 1.0f })
			{
				draw(wood, { 1.7f, 0.72f, side - 0.8f }, { 2.5f, 0.78f, side + 0.8f });
				draw(Steel(), { 1.75f, 0.0f, side - 0.75f }, { 2.45f, 0.72f, side - 0.7f });
				draw(Steel(), { 1.75f, 0.0f, side + 0.7f }, { 2.45f, 0.72f, side + 0.75f });
				draw(plastic, { 1.85f, 0.92f, side - 0.42f }, { 1.89f, 1.42f, side + 0.42f });
				draw(Glow(look.Accent, 1.8f), { 1.895f, 0.95f, side - 0.39f }, { 1.905f, 1.39f, side + 0.39f });
				draw(plastic, { 1.8f, 0.78f, side - 0.12f }, { 1.95f, 0.92f, side + 0.12f });
				addChair(2.9f, side);
			}

			for (int i = 0; i < 3; ++i)
			{
				const float y = 1.6f + 0.6f * float(i);
				draw(wood, { 3.65f, y, -1.8f }, { 3.99f, y + 0.04f, 1.8f });

				for (float book = -1.7f; book < 1.5f; book += 0.18f + 0.12f * float(chamber.Random() % 4u))
				{
					const bool red = chamber.Random() % 2u == 0;
					draw(red ? GetMaterial("Binder red", glm::vec3(0.3f, 0.07f, 0.05f), 0.0f, 0.7f)
							 : GetMaterial("Binder blue", glm::vec3(0.07f, 0.13f, 0.26f), 0.0f, 0.7f),
						{ 3.7f, y + 0.04f, book }, { 3.95f, y + 0.34f, book + 0.12f });
				}
			}

			break;
		case 1: // Where they watch from.
			draw(plastic, { 0.75f, 0.0f, -1.85f }, { 1.35f, 0.95f, 1.85f });

			for (int i = 0; i < 14; ++i)
			{
				const float aside = -1.7f + 0.26f * float(i);
				draw(Glow(SignalColor(chamber.Random() % 5u), 3.0f), { 1.0f, 0.95f, aside }, { 1.1f, 0.97f, aside + 0.12f });
			}

			addChair(1.9f, -0.9f);
			addChair(1.9f, 0.9f);
			draw(plastic, { 3.87f, 1.2f, -1.6f }, { 3.99f, 3.2f, 1.6f });

			for (int i = 0; i < 6; ++i)
			{
				const float aside = -1.5f + float(i % 3) * 1.02f;
				const float y = 1.3f + float(i / 3) * 0.93f;
				draw(Glow(i % 2 == 0 ? look.Accent : look.Lamp, 1.2f), { 3.84f, y, aside }, { 3.86f, y + 0.83f, aside + 0.94f });
			}

			break;
		case 2: // Machines.
			for (int rack = 0; rack < 4; ++rack)
			{
				const float aside = -1.85f + 0.95f * float(rack);
				draw(plastic, { 2.4f, 0.0f, aside }, { 3.8f, 3.0f, aside + 0.8f });

				for (int i = 0; i < 9; ++i)
				{
					if (chamber.Random() % 4u != 0)
					{
						const float y = 0.3f + 0.28f * float(i);
						const float width = 0.05f + 0.1f * float(chamber.Random() % 5u);
						draw(Glow(chamber.Random() % 5u == 0 ? glm::vec3(1.0f, 0.4f, 0.1f) : look.Accent, 3.0f),
							{ 2.38f, y, aside + 0.1f }, { 2.41f, y + 0.04f, aside + 0.1f + width });
					}
				}
			}

			break;
		case 3: // A lab.
			draw(Steel(), { 2.9f, 0.0f, -1.9f }, { 3.9f, 0.9f, 1.9f });

			for (int i = 0; i < 4; ++i)
			{
				const float aside = -1.45f + 0.97f * float(i);
				const auto cylinder = GetMesh(Engine::BuiltinMesh::Cylinder);
				Place(chamber, "Lab tank", cylinder, Glow(SignalColor(chamber.Random() % 5u), 1.4f), at(3.4f, 1.6f, aside),
					{ 0.5f, 1.3f, 0.5f });
				Place(chamber, "Lab cap", cylinder, Steel(), at(3.4f, 2.3f, aside), { 0.6f, 0.12f, 0.6f });
				Place(chamber, "Lab foot", cylinder, Steel(), at(3.4f, 0.95f, aside), { 0.6f, 0.1f, 0.6f });
			}

			draw(wood, { 1.4f, 0.8f, -1.2f }, { 2.0f, 0.86f, 1.2f });
			draw(Steel(), { 1.6f, 0.0f, -0.1f }, { 1.8f, 0.8f, 0.1f });
			break;
		default: // Plants.
			for (int i = 0; i < 3; ++i)
			{
				const float aside = -1.3f + 1.3f * float(i);
				draw(wood, { 2.2f, 0.0f, aside - 0.5f }, { 3.4f, 0.5f, aside + 0.5f });

				if (HasRenderer())
				{
					Place(chamber, "Plant", BushMesh(*GetRenderServices()), GetMaterial("Leaves", LeafColor, 0.0f, 0.6f),
						at(2.8f, 0.48f, aside), glm::vec3(1.0f + 0.5f * float(i % 2)));
				}
			}

			draw(Glow({ 1.0f, 0.35f, 0.8f }, 3.0f), { 2.6f, 3.4f, -1.6f }, { 2.9f, 3.46f, 1.6f });
			break;
		}
	}

	void PortalEndless::BuildLights(Chamber& chamber)
	{
		constexpr int Step = 4; // Cells.
		const Arena& arena = chamber.Plan;
		const BiomeLook& look = LookOf(arena.Style);
		std::vector<glm::ivec2> lamps;

		for (int z = 0; z < arena.Depth; z += Step)
		{
			for (int x = 0; x < arena.Width; x += Step)
			{
				// Where there is the most room.
				glm::ivec2 best(-1);
				float bestRoom = -1000.0f;
				const glm::vec2 middle(float(x) + 1.5f, float(z) + 1.5f);

				for (int i = 0; i < Step * Step; ++i)
				{
					const glm::ivec2 c(x + i % Step, z + i / Step);

					if (!arena.IsOpen(c))
					{
						continue;
					}

					const float room = float(arena.At(c).Ceiling - arena.At(c).Floor) - 1.5f * glm::distance(glm::vec2(c), middle);

					if (room > bestRoom)
					{
						best = c;
						bestRoom = room;
					}
				}

				if (best.x >= 0)
				{
					lamps.push_back(best);
				}
			}
		}

		const auto cylinder = GetMesh(Engine::BuiltinMesh::Cylinder);
		const bool flat = arena.Style == Biome::Clinic || arena.Style == Biome::Cryo;
		const auto heightOf = [&](const glm::ivec2& c)
		{
			return float(arena.At(c).Ceiling - arena.At(c).Floor);
		};

		for (std::size_t i = 0; i < lamps.size(); ++i)
		{
			const float top = float(arena.At(lamps[i]).Ceiling);
			const float height = heightOf(lamps[i]);
			const float drop = flat ? 0.1f : std::min(1.2f + 0.35f * float(chamber.Random() % 6u), height * 0.3f);
			const glm::vec3 color = !flat && i % 4 == 2 ? glm::mix(look.Accent, look.Lamp, 0.35f) : look.Lamp;
			glm::vec3 position = FromArena(chamber, arena.Middle(lamps[i]));
			position.y = top - drop;

			if (flat)
			{
				Place(chamber, "Lamp", GetMesh(Engine::BuiltinMesh::Cube), Glow(color, 5.0f), position + Up * 0.06f, { 2.6f, 0.06f, 1.0f });
			}
			else
			{
				Place(chamber, "Lamp cable", cylinder, Steel(), position + Up * (drop * 0.5f + 0.1f), { 0.05f, drop - 0.2f, 0.05f });
				Place(chamber, "Lamp shade", cylinder, Steel(), position + Up * 0.18f, { 1.1f, 0.24f, 1.1f });
				Place(chamber, "Lamp", cylinder, Glow(color, 6.0f), position, { 0.95f, 0.08f, 0.95f });
			}

			// Low enough to reach the floor.
			const float below = std::clamp(height * 0.35f, 1.5f, 9.0f);
			const float reach = std::clamp(height * 0.6f, 8.0f, 15.0f);
			position.y = top - std::max(below, drop + 0.5f);
			PlaceLight(chamber, Engine::LightKind::Point, position, color, 1.5f * look.Light * reach * reach, reach * 2.4f, false);
		}

		// One that casts shadows.
		const auto highest = std::max_element(lamps.begin(), lamps.end(),
			[&](const glm::ivec2& a, const glm::ivec2& b)
			{
				return heightOf(a) < heightOf(b);
			});

		if (highest != lamps.end())
		{
			const float height = heightOf(*highest);
			glm::vec3 position = FromArena(chamber, arena.Middle(*highest));
			position.y = float(arena.At(*highest).Ceiling) - std::min(4.0f, height * 0.4f);
			PlaceLight(chamber, Engine::LightKind::Spot, position, look.Lamp, 6.5f * look.Light * height * height, height * 2.0f + 8.0f, true);
		}
	}

	void PortalEndless::BuildScenery(Chamber& chamber)
	{
		const Arena& arena = chamber.Plan;
		const BiomeLook& look = LookOf(arena.Style);
		const auto cylinder = GetMesh(Engine::BuiltinMesh::Cylinder);
		const std::uint32_t pipe = GetMaterial("Scenery pipe", glm::vec3(0.34f, 0.36f, 0.4f), 1.0f, 0.4f);
		const std::uint32_t rust = GetMaterial("Scenery rust", glm::vec3(0.36f, 0.15f, 0.06f), 0.5f, 0.7f);

		// Black stretches of wall with nothing on them.
		struct Face
		{
			glm::ivec2 Cell{ 0 };
			int Way = 0;
			float Low = 0.0f;
			float High = 0.0f;
		};
		std::vector<Face> faces;
		const auto isUsed = [&](const glm::ivec2& c, int way)
		{
			const auto isOn = [&](const glm::vec3& position, const glm::vec3& normal)
			{
				return Arena::CellOf(position + normal * 0.5f) == c && glm::dot(normal, Arena::Along(way)) < -0.9f;
			};
			const bool door = (c == arena.Entry.Cell && way == arena.Entry.Way) || (c == arena.Exit.Cell && way == arena.Exit.Way);
			return door
				|| std::any_of(arena.Devices.begin(), arena.Devices.end(),
					[&](const Arena::Device& device)
					{
						const glm::vec3 along = Arena::Along(device.Way);
						const glm::vec3 out = Arena::Along(device.OutWay);
						const float back = Arena::MouthFromWall;
						return (device.Kind == Kind::Stream && isOn(device.From, along))
							|| (device.Kind == Kind::Vent && (isOn(device.From - along * back, along) || isOn(device.To - out * back, out)));
					})
				|| std::any_of(arena.Jobs.begin(), arena.Jobs.end(),
					[&](const Arena::Job& job)
					{
						return job.Kind == JobKind::Ray && (isOn(job.Position, job.Normal) || isOn(job.Source, job.SourceNormal));
					});
		};

		for (int z = 0; z < arena.Depth; ++z)
		{
			for (int x = 0; x < arena.Width; ++x)
			{
				const glm::ivec2 c(x, z);

				if (!arena.IsOpen(c) || arena.At(c).Slant != Arena::None)
				{
					continue;
				}

				for (int way = 0; way < 4; ++way)
				{
					const glm::ivec2 wall = arena.WallOf(c, way)[0];
					std::uint32_t bands = 0;

					for (int band = std::max(arena.BandOf(float(wall.x) + 0.01f), 0);
						band <= std::min(arena.BandOf(float(wall.y) - 0.01f), 31); ++band)
					{
						bands |= 1u << band;
					}

					if (wall.y - wall.x >= 5 && ((arena.At(c).White[std::size_t(way)] | arena.At(c).Window[std::size_t(way)]) & bands) == 0
						&& !isUsed(c, way))
					{
						faces.push_back({ c, way, float(wall.x), float(wall.y) });
					}
				}
			}
		}

		std::shuffle(faces.begin(), faces.end(), chamber.Random);
		faces.resize(std::min<std::size_t>(faces.size(), 34));

		for (std::size_t i = 0; i < faces.size(); ++i)
		{
			const Face& face = faces[i];
			const glm::vec3 along = Arena::Along(face.Way);
			const glm::vec3 across = glm::abs(glm::vec3(along.z, 0.0f, along.x));
			const float tall = face.High - face.Low;
			glm::vec3 foot = FromArena(chamber, arena.Middle(face.Cell)) + along * (CellSize * 0.5f);
			foot.y = face.Low;
			const auto at = [&](float out, float up, float aside)
			{
				return foot - along * out + Up * up + across * aside;
			};
			const auto addStrip = [&](const glm::vec3& color, float brightness)
			{
				const float aside = Roll(chamber, -1.4f, 1.4f);
				WayBlock(chamber, PartKind::Glow, foot, face.Way, { -0.05f, 0.6f, aside - 0.05f },
					{ 0.0f, std::min(tall - 0.6f, 7.0f), aside + 0.05f }, Glow(color, brightness));
			};
			const auto addPipes = [&](std::uint32_t material, int count, float size)
			{
				for (int k = 0; k < count; ++k)
				{
					const float radius = size * Roll(chamber, 0.5f, 1.0f);
					const float aside = -1.5f + 3.0f * (float(k) + 0.5f) / float(count);
					Place(chamber, "Pipe", cylinder, material, at(radius + 0.06f, tall * 0.5f, aside), { radius * 2.0f, tall - 0.04f, radius * 2.0f });

					for (float y = 0.8f; y < tall; y += 2.6f)
					{
						Place(chamber, "Pipe band", cylinder, Steel(), at(radius + 0.06f, y, aside), { radius * 2.5f, 0.14f, radius * 2.5f });
					}
				}
			};

			// Flat on the wall, below the trails: it is all in their maps. One comes down from the
			// top, and where there is room another up from the foot.
			const auto addCovers = [&](CoverKind kind)
			{
				if (!HasRenderer())
				{
					return;
				}

				const auto add = [&](float from, float height, bool down)
				{
					const entt::entity entity = Place(chamber, "Cover", GetMesh(Engine::BuiltinMesh::Plane),
						MakeCoverMaterial(*GetRenderServices(), kind), at(CoverOut, from + height * 0.5f, 0.0f), { CellSize, 1.0f, height }, -along);
					const glm::vec3 out = Along(chamber, -along);
					const glm::vec3 to = down ? -Up : Up;
					GetRegistry().get<Engine::Transform>(entity).SetRotation(
						glm::normalize(glm::quat_cast(glm::mat3(glm::cross(out, to), out, to))));
				};

				// All the same height, so they go on in each other.
				const float top = std::min(tall, 4.6f);
				constexpr float Foot = 3.0f;
				add(tall - top, top, true);

				if (tall > top + Foot && !arena.At(face.Cell).Water)
				{
					add(0.0f, Foot, false);
				}
			};

			switch (arena.Style)
			{
			case Biome::Foundry:
				if (i % 3 == 2)
				{
					addStrip(look.Accent, 7.0f);
				}
				else
				{
					addPipes(i % 2 == 0 ? rust : pipe, 1 + int(chamber.Random() % 3u), 0.32f);
				}

				break;
			case Biome::Reactor:
				if (i % 2 == 0)
				{
					Place(chamber, "Rod", cylinder, Glow(look.Accent, 3.5f), at(0.3f, tall * 0.5f, 0.0f), { 0.22f, tall * 0.7f, 0.22f });

					for (float y = tall * 0.2f; y < tall * 0.8f; y += 1.5f)
					{
						Place(chamber, "Rod band", cylinder, Steel(), at(0.3f, y, 0.0f), { 0.5f, 0.3f, 0.5f });
					}
				}
				else
				{
					addPipes(pipe, 2, 0.16f);
				}

				break;
			case Biome::Overgrown:
				addCovers(CoverKind::Ivy);
				break;
			case Biome::Cryo:
				addCovers(CoverKind::Frost);
				break;
			case Biome::Archive:
				addStrip(i % 3 == 0 ? look.Accent : look.Lamp, 4.0f);
				break;
			case Biome::Clinic:
				addStrip(i % 2 == 0 ? look.Lamp : look.Accent, 5.0f);
				break;
			default:
				if (i % 3 == 0)
				{
					addPipes(pipe, 2, 0.14f);
				}
				else
				{
					addStrip(i % 2 == 0 ? look.Accent : look.Lamp, 6.0f);
				}

				break;
			}
		}

		// What floats in the air, or falls.
		Swim::Render::ParticleEmitterDesc air;
		air.Capacity = 500;
		air.Rate = 60.0f;
		air.Shape = Swim::Render::ParticleShape::Box;
		air.ShapeExtent = { 16.0f, 8.0f, 16.0f };
		air.ConeAngle = 3.1f;
		air.SpeedMin = 0.02f;
		air.SpeedMax = 0.3f;
		air.Gravity = { 0.0f, look.Rise * 0.25f, 0.0f };
		air.LifetimeMin = 4.0f;
		air.LifetimeMax = 8.0f;
		air.SizeMin = 0.012f;
		air.SizeMax = arena.Style == Biome::Overgrown || arena.Style == Biome::Cryo ? 0.05f : 0.03f;
		air.Material = Swim::Render::ParticleMaterial::Glow;
		const glm::vec3 color = look.Motes * (arena.Style == Biome::Foundry ? 5.0f : 0.9f);
		air.ColorOverLife.KeyCount = 3;
		air.ColorOverLife.Times = { 0.0f, 0.3f, 1.0f, 1.0f };
		air.ColorOverLife.Colors = { { { color.r, color.g, color.b, 0.0f }, { color.r, color.g, color.b, 1.0f },
			{ color.r, color.g, color.b, 0.0f }, { color.r, color.g, color.b, 0.0f } } };
		chamber.Air = PlaceEmitter(chamber, "Air", air, glm::vec3(0.0f), false);
	}

} // namespace Game
