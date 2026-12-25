#pragma once

#include "Engine/Runtime/Procedural/FlatMesh.h"
#include "Engine/Runtime/Procedural/SurfaceTextures.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Engine
{
	struct RenderServices;
} // namespace Engine

// Meshes and materials a game makes in code: prepared by helper threads, registered with the
// renderer by the main thread, once per name.
namespace Engine::Procedural
{

	using MeshHandle = Engine::MeshLibrary::MeshHandle;
	using TextureHandle = Engine::MeshLibrary::TextureHandle;

	struct MaterialSpec
	{
		std::string Name;
		const TextureImage* Color = nullptr;	// sRGB.
		const TextureImage* Surface = nullptr;	// Linear: g roughness, b metal.
		const TextureImage* Emissive = nullptr; // sRGB.
		const TextureImage* Normal = nullptr;	// Tangent space.
		float NormalScale = 1.0f;
		// Raw palette images (64 x 64) instead of TextureImages.
		const std::vector<std::uint8_t>* ColorPixels = nullptr;
		const std::vector<std::uint8_t>* SurfacePixels = nullptr;
		const std::vector<std::uint8_t>* EmissivePixels = nullptr;
		int PixelsSize = 64;
		glm::vec3 Tint{ 1.0f };
		glm::vec3 EmissiveFactor{ 0.0f };
		float Metallic = 0.0f;
		float Roughness = 0.6f;
		bool PointSampled = false;
		bool Mips = true;
		int Cells = 0; // An atlas of this many cells across: no mip in which they would run together.
		bool DoubleSided = false;
		bool Body = false;	 // Moves: the rain wets it as a car, not as ground and walls.
		bool Masked = false; // Cut out by the colour texture's alpha.
		float Cutoff = 0.4f;
		bool Water = false; // Moving water: NormalScale is how choppy, Flow the current in m/s.
		float Flow = 0.0f;
		bool CarPaint = false; // See Engine::MaterialDesc::CarPaint.
		glm::vec4 PaintEffect{ 0.0f };
		float LandTile = 0.0f; // Ground: laid on from world space, this many metres to a tile.
	};

	// A material with its textures' mips built, ready to publish. Making one is the slow part
	// and needs no renderer: helper threads do it, the main thread only registers the result.
	struct PreparedMaterial
	{
		struct Image
		{
			std::string Name; // Empty: the material has none.
			Swim::Assets::TextureAsset Asset;
		};

		Engine::MaterialDesc Desc;
		Image Color;
		Image Surface;
		Image Emissive;
		Image Normal;
	};

	PreparedMaterial PrepareMaterial(const MaterialSpec& spec);

	PreparedMaterial PrepareColorMaterial(const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive = glm::vec3(0.0f), bool transparent = false, float alpha = 1.0f);

	std::uint32_t RegisterMaterial(Engine::RenderServices& render, PreparedMaterial material);

	// Creates or updates the material named spec.Name and its textures.
	std::uint32_t MakeMaterial(Engine::RenderServices& render, const MaterialSpec& spec);

	// A flat-colour material.
	std::uint32_t MakeColorMaterial(Engine::RenderServices& render, const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive = glm::vec3(0.0f), bool transparent = false, float alpha = 1.0f);

	MeshHandle RegisterMesh(Engine::RenderServices& render, const std::string& name, const FlatMesh& mesh, float tileMetres = 1.2f);

	struct PreparedMesh
	{
		std::string Name;
		Swim::Assets::MeshAsset Asset;
	};

	PreparedMesh PrepareMesh(std::string name, const FlatMesh& mesh, float tileMetres = 1.2f);

} // namespace Engine::Procedural
