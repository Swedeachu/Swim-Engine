#pragma once

#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/SceneLoader.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace Game
{

	// What the portal scenes are built of.
	enum class PartKind : std::uint8_t
	{
		Ceramic, // White panes. Takes rifts.
		Stone,	 // Black composite panes.
		Metal,
		Hazard,	 // Glowing coolant. The pits hold water instead (MurkSurfaces).
		Glow, // Drawn only.
	};

	inline constexpr std::size_t PartKindCount = 5;

	// A box from corner to corner, in metres, then turned around its middle.
	struct Part
	{
		PartKind Kind = PartKind::Stone;
		glm::vec3 Min{ 0.0f };
		glm::vec3 Max{ 0.0f };
		glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };

		bool IsTurned() const { return Rotation != glm::quat(1.0f, 0.0f, 0.0f, 0.0f); }
	};

	// Has the loader make the maps of all the materials below on other threads. Without that
	// they are made when first needed, which takes seconds.
	void LoadPartMaps(Engine::SceneLoader& loader, Engine::RenderServices& render);

	// The materials by kind, with maps made in code (once; later calls return the same).
	std::array<std::uint32_t, PartKindCount> MakePartMaterials(Engine::RenderServices& render);

	// The white or black panes in another colour, with the same maps.
	std::uint32_t MakePaneMaterial(Engine::RenderServices& render, PartKind kind, const glm::vec3& color);

	// What can grow on a wall: one patch, 4 m wide, with its own relief and an outline cut out
	// of it. Thickest at its upper edge, and gone before the others. Uses MakePlane.
	enum class CoverKind : std::uint8_t
	{
		Frost,
		Ivy,
	};

	std::uint32_t MakeCoverMaterial(Engine::RenderServices& render, CoverKind kind);

	// What a part's mesh is registered as.
	std::string GetPartMeshName(const Part& part);

	// A part's mesh around its centre, textured by where it stands so neighbours line up.
	// Tiles repeat every 2 m, so parts of one size that stand alike share a mesh.
	Engine::MeshLibrary::MeshHandle GetPartMesh(Engine::RenderServices& render, const Part& part);

} // namespace Game
