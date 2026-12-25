#pragma once

#include "Chambers/PortalParts.h"

#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace Engine
{
	class Scene;
	struct ModelPiece;
}

namespace Portals
{

	// The files the chambers are furnished with. Tools/Bake makes them; anybody may change them.
	inline constexpr const char* DevicesFolder = "Models/Devices"; // A file for each shape.
	inline constexpr const char* FittingsFolder = "Models/Fittings"; // The endless chambers': as large as they are there.
	inline constexpr const char* CasterFile = "Models/Caster.glb";

	// Has all of them read on helper threads.
	void StartArt(Engine::Scene& scene);

	// How far along that is: 1 when everything is there. A step for a SceneLoader.
	float UpdateArt(Engine::Scene& scene);

	// A model of DevicesFolder, to be placed with any material. Invalid until it is read.
	Engine::MeshLibrary::MeshHandle GetShape(const Engine::Scene& scene, std::string_view name);

	// A model of FittingsFolder with its materials. Null until it is read.
	const Engine::ModelPiece* GetFitting(const Engine::Scene& scene, std::string_view name);

	// "Steel": Materials/Steel.swimmat.
	std::uint32_t GetMaterialFile(const Engine::Scene& scene, std::string_view name);

	// The materials by kind.
	std::array<std::uint32_t, PartKindCount> GetPartMaterials(const Engine::Scene& scene);

	// The white or black panes in another colour, with the same pictures.
	std::uint32_t GetPaneMaterial(const Engine::Scene& scene, PartKind kind, const glm::vec3& color);

	// What can grow on a wall: one patch, 4 m wide, with its own relief and an outline cut out
	// of it. Thickest at its upper edge, and gone before the others. Uses MakePlane.
	enum class CoverKind : std::uint8_t
	{
		Frost,
		Ivy,
	};

	std::uint32_t GetCoverMaterial(const Engine::Scene& scene, CoverKind kind);

} // namespace Portals
