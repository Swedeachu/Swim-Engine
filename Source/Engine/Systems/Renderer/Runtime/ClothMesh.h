#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Engine
{

	class ClothSheet;

	// A ClothSheet drawn as a skinned mesh with one joint per particle: register the mesh once
	// (SceneRenderBridge::RegisterSkinnedMesh), put it on an entity (SkinnedMeshRenderer) and
	// hand that a palette whenever ClothSheet::GetRevision changes. The mesh and its ClothPose
	// are bound to the sheet's rest positions: make both before the rest changes (KeepAsRest).
	namespace ClothMesh
	{

		// Every link as a round cord of its radius (metres; one for all, or one per link).
		// Texture coordinates run round (0..1) and along (metres).
		ProceduralMeshes::SkinnedMeshData MakeCords(const ClothSheet& sheet, std::span<const float> radii, int sides = 4);

		// A columns x rows sheet (ClothSheet::MakeGrid) as one surface; draw it double-sided.
		ProceduralMeshes::SkinnedMeshData MakeSurface(const ClothSheet& sheet, int columns, int rows);

	} // namespace ClothMesh

	// Turns a sheet's particles into its mesh's joints, each turned as the links round it are.
	class ClothPose
	{

	  public:

		ClothPose() = default;

		explicit ClothPose(const ClothSheet& sheet);

		// width: how many times thicker than modelled cords are drawn (a cord thinner than a
		// pixel breaks up; its owner widens it with the distance). 1 for surfaces.
		void Compute(const ClothSheet& sheet, std::vector<std::array<float, 12>>& palette, float width = 1.0f) const;

	  private:

		// The particles whose difference gives the frame's two directions.
		struct Frame
		{
			std::array<std::uint32_t, 2> Along{};
			std::array<std::uint32_t, 2> Across{};
			glm::mat3 Unturn{ 1.0f }; // The inverse of the frame at rest.
		};

		static glm::mat3 Turn(std::span<const glm::vec3> positions, const Frame& frame);

		std::vector<Frame> frames;
		std::vector<glm::vec3> bind;

	};

} // namespace Engine
