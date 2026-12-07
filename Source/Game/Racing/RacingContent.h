#pragma once

#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/RacingTextures.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine
{
	struct RenderServices;
} // namespace Engine

// Registers the racing game's meshes, textures and materials with the renderer (once per
// name; scenes call these again on every visit and get the same handles back).
namespace Game::Racing
{

	using MeshHandle = Engine::MeshLibrary::MeshHandle;
	using TextureHandle = Engine::MeshLibrary::TextureHandle;

	struct MaterialSpec
	{
		std::string Name;
		const TextureImage* Color = nullptr;	// sRGB.
		const TextureImage* Surface = nullptr;	// Linear: g roughness, b metal.
		const TextureImage* Emissive = nullptr; // sRGB.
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
		bool DoubleSided = false;
	};

	// Creates or updates the material named spec.Name and its textures.
	std::uint32_t MakeMaterial(Engine::RenderServices& render, const MaterialSpec& spec);

	// A flat-colour material.
	std::uint32_t MakeColorMaterial(Engine::RenderServices& render, const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive = glm::vec3(0.0f), bool transparent = false, float alpha = 1.0f);

	MeshHandle RegisterMesh(Engine::RenderServices& render, const std::string& name, const FlatMesh& mesh, float tileMetres = 1.2f);

	struct CarMeshes
	{
		MeshHandle Body;
		MeshHandle Wreck;
		MeshHandle WheelFront;
		MeshHandle WheelRear;
	};

	// The meshes of a body style (registered on first use).
	const CarMeshes& GetCarMeshes(Engine::RenderServices& render, BodyStyle style);

	// The paint-job material: a palette coloured `paint` with `stripe` stripes. `key` names it.
	std::uint32_t GetCarMaterial(Engine::RenderServices& render, const std::string& key, const glm::vec3& paint, const glm::vec3& stripe);

	// The paint-job material with its brake lights glowing (swapped in while braking).
	std::uint32_t GetCarBrakeMaterial(Engine::RenderServices& render, const std::string& key, const glm::vec3& paint, const glm::vec3& stripe);

	// Traffic: wheels baked into the body (they never steer), and its crumpled twin.
	struct TrafficMeshes
	{
		MeshHandle Body;  // Wheels baked in.
		MeshHandle Wreck; // Crumpled, wheels baked in.
		MeshHandle Bare;  // Without wheels, for separate spinning ones.
		MeshHandle WheelFront;
		MeshHandle WheelRear;
	};

	const TrafficMeshes& GetTrafficMeshes(Engine::RenderServices& render, BodyStyle style);

	// Civilian paint jobs: dull, sun-faded colours (index wraps).
	std::uint32_t GetTrafficMaterial(Engine::RenderServices& render, int index);
	inline constexpr int TrafficPaintCount = 10;

	MeshHandle GetDebrisMesh(Engine::RenderServices& render, int kind);

	MeshHandle GetTrophyMesh(Engine::RenderServices& render, int place);

	// A unit cube and sphere for particles-as-geometry (sparks, glass) and markers.
	MeshHandle GetCubeMesh(Engine::RenderServices& render);

	// Shared trophy/podium palette material (gold, silver, bronze, wood swatches).
	std::uint32_t GetTrophyMaterial(Engine::RenderServices& render);

	// The stripe colour that goes with a paint.
	glm::vec3 StripeFor(const glm::vec3& paint);

} // namespace Game::Racing
