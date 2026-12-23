#pragma once

#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/RacingTextures.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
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

	// Every car, traffic vehicle and paint job of the game, made on helper threads the first
	// time something asks for it. Until they are registered the Get functions below still work:
	// they build what they need themselves, there and then.
	class VehicleContent
	{

	  public:

		using MaterialMaker = std::function<std::vector<PreparedMaterial>()>;

		// Starts the work unless it has been done. extras: more materials to make along with it.
		static void Start(Engine::RenderServices& render, const std::filesystem::path& textures, std::vector<MaterialMaker> extras = {});

		// Publishes what is finished, for at most about `seconds`. True once all of it is.
		static bool Update(Engine::RenderServices& render, double seconds = 0.003);

		static bool IsReady();

		// On the GPU too.
		static bool IsResident(Engine::RenderServices& render);

	};

	struct CarMeshes
	{
		MeshHandle Body;
		MeshHandle Wreck;
		MeshHandle WheelFront;
		MeshHandle WheelRear;
	};

	// The meshes of a body style (registered on first use).
	const CarMeshes& GetCarMeshes(Engine::RenderServices& render, BodyStyle style);

	// The material of a paint job (one for each look, kept).
	std::uint32_t GetCarMaterial(Engine::RenderServices& render, const CarLook& look);

	// The paint-job material with its brake lights glowing (swapped in while braking).
	std::uint32_t GetCarBrakeMaterial(Engine::RenderServices& render, const CarLook& look);

	// The same palette in two plain, dull colours (burnt out wrecks, the trophy). `key` names it.
	std::uint32_t GetPlainCarMaterial(Engine::RenderServices& render, const std::string& key, const glm::vec3& paint, const glm::vec3& stripe);

	// Traffic: wheels baked into the body (they never steer), and its crumpled twin.
	struct TrafficMeshes
	{
		MeshHandle Body;  // Wheels baked in.
		MeshHandle Wreck; // Crumpled, wheels baked in.
		MeshHandle Bare;  // Without wheels, for separate spinning ones.
		MeshHandle WheelFront;
		MeshHandle WheelRear;
		float Bottom = 0.0f; // Of the wheels, from the body's middle.
	};

	const TrafficMeshes& GetTrafficMeshes(Engine::RenderServices& render, BodyStyle style);

	// Civilian paint jobs: dull, sun-faded colours (index wraps).
	// What is left of any car when it has burnt.
	std::uint32_t GetBurntCarMaterial(Engine::RenderServices& render);

	std::uint32_t GetTrafficMaterial(Engine::RenderServices& render, int index);
	inline constexpr int TrafficPaintCount = 10;

	MeshHandle GetDebrisMesh(Engine::RenderServices& render, int kind);

	MeshHandle GetTrophyMesh(Engine::RenderServices& render, int place);

	// A unit cube and sphere for particles-as-geometry (sparks, glass) and markers.
	MeshHandle GetCubeMesh(Engine::RenderServices& render);

	// Shared trophy/podium palette material (gold, silver, bronze, wood swatches).
	std::uint32_t GetTrophyMaterial(Engine::RenderServices& render);

} // namespace Game::Racing
