#pragma once

#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace Portals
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

	// What a part's mesh is registered as.
	std::string GetPartMeshName(const Part& part);

	// A part's mesh around its centre, textured by where it stands so neighbours line up.
	// Tiles repeat every 2 m, so parts of one size that stand alike share a mesh.
	Engine::MeshLibrary::MeshHandle GetPartMesh(Engine::RenderServices& render, const Part& part);

	// The same for an entity that is scaled to the part's size, as the editor shows it. Its name;
	// the caller unregisters it.
	std::string RegisterUnitPart(Engine::RenderServices& render, const Part& part);

} // namespace Portals
