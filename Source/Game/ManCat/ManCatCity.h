#pragma once

#include "Game/ManCat/ManCatRig.h"

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// Port Feline: an island city of brick and stone in the rain, built from boxes. Everything
// solid is an axis-aligned box: the game collides with them, grapples to their top edges and
// the rain stops at their roofs. Prepare() makes all the geometry and textures (any thread,
// cached); Spawn() puts them in a scene.
namespace Game::ManCat
{

	struct Box
	{
		glm::vec3 Min{ 0.0f };
		glm::vec3 Max{ 0.0f };

		glm::vec3 Centre() const { return 0.5f * (Min + Max); }
		glm::vec3 Half() const { return 0.5f * (Max - Min); }
	};

	enum class CityMaterial : std::uint8_t
	{
		Brick,
		Concrete,
		Glass,
		Roof,
		Stone,
		Asphalt,
		Sidewalk,
		Metal,
		Wood,
		ContainerRed,
		ContainerBlue,
		ContainerGreen,
		LampGlow,
		ClockFace,
		Skyline,
		Mountains,
		Seawall,
		Puddle, // Scattered decals: dark, mirror-smooth water with ragged edges.
		Count
	};

	struct CityPiece
	{
		std::string Name;
		CityMaterial Material = CityMaterial::Concrete;
		std::string SignTexture; // Signs: their own emissive texture instead of Material.
		glm::vec3 Emission{ 0.0f };
		glm::vec3 Position{ 0.0f };
		Engine::ProceduralMeshes::MeshData Mesh;
		bool Shadows = true;
	};

	struct CityLight
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Color{ 1.0f };
		float Intensity = 100.0f;
		float Range = 12.0f;
		bool Spot = false;
		glm::vec3 Direction{ 0.0f, -1.0f, 0.0f };
	};

	struct CityTexture
	{
		std::string Name;
		TextureImage Image;
		bool Srgb = true;
		bool Mips = true;
	};

	enum class ArenaTheme : std::uint8_t
	{
		Plaza,
		Docks,
		Alley,
		Rooftop,
		Market,
	};

	struct Arena
	{
		std::string Name;
		ArenaTheme Theme = ArenaTheme::Plaza;
		glm::vec3 Centre{ 0.0f }; // On the floor.
		float Radius = 14.0f;
		int Thugs = 3;
		int BatThugs = 2;
		int Ninjas = 0;
		std::vector<glm::vec3> Chairs;
		std::string Ambience; // Loop file.
	};

	struct Perch
	{
		glm::vec3 Position{ 0.0f }; // Where the feet go.
		float Yaw = 0.0f;			// Facing (radians, 0 = -Z).
	};

	struct CityData
	{
		std::vector<Box> Solids;
		std::vector<CityPiece> Pieces;
		std::vector<CityTexture> Textures;
		std::vector<CityLight> Lights;
		std::vector<glm::vec3> Steam;
		std::vector<glm::vec3> Fires;
		std::vector<Arena> Arenas;
		std::vector<Perch> Perches;
		Perch Start;
		Perch MenuPerch;
		glm::vec3 ClockTower{ 0.0f };
		// Rain occlusion: the highest roof per cell.
		glm::vec2 OcclusionOrigin{ 0.0f };
		float OcclusionCell = 2.0f;
		std::uint32_t OcclusionSize = 0;
		std::vector<float> Occlusion;
		float Radius = 190.0f; // Of the island.
	};

	inline constexpr float BarrierRadius = 420.0f;
	inline constexpr float SeaLevel = -2.6f;

	// Built once per process (the loading screen calls it off the main thread).
	std::shared_ptr<const CityData> PrepareCity();

	// Whether PrepareCity has finished (it may be running on another thread).
	bool IsCityReady();

	// --- Queries on the solids ------------------------------------------------------------------

	// The highest floor under (x, z) at or below `fromY` + `step`.
	float GroundAt(const CityData& city, float x, float z, float fromY, float step = 0.6f);

	// Pushes a standing cylinder out of every box it overlaps sideways. True when it touched one.
	bool PushOut(const CityData& city, glm::vec3& feet, float radius, float height, glm::vec3* wallNormal = nullptr);

	struct LedgeHit
	{
		glm::vec3 Point{ 0.0f }; // On the top edge.
		glm::vec3 Outward{ 0.0f }; // Horizontal, away from the box.
		float Angle = 0.0f;		   // From the aim, radians.
		float Distance = 0.0f;
	};

	// The top edge nearest the aim (any box), within `maxAngle` and `maxDistance` of `eye`.
	std::optional<LedgeHit> FindLedge(const CityData& city, const glm::vec3& eye, const glm::vec3& aim, const glm::vec3& from, float maxAngle,
		float maxDistance);

	// Whether the segment is clear of every box (a little short of `to`).
	bool LineOfSight(const CityData& city, const glm::vec3& from, const glm::vec3& to);

	// Puts the city in the scene: meshes, materials, colliders, lights. Returns the entities.
	std::vector<entt::entity> SpawnCity(Engine::Scene& scene, const CityData& city);

	// Materials for the characters (created once): body, fur, eyes, cape, and the ice that freezes.
	struct CharacterMaterials
	{
		std::uint32_t Hero = 0;
		std::uint32_t Thug = 0;
		std::uint32_t Fur = 0;
		std::uint32_t Eyes = 0;
		std::uint32_t Cape = 0;
		std::uint32_t Ice = 0;
	};

	CharacterMaterials EnsureCharacterAssets(Engine::Scene& scene);

	// --- Loading behind the loading screen (main thread) -----------------------------------------

	// Starts making everything on helper threads: the city, its textures with their mips, its
	// meshes, the characters and the sky. Once per process; later calls do nothing.
	void StartContent(Engine::Scene& scene);

	// The characters and the sky are made: EnsureCharacterAssets and NightCity::Enter will not wait.
	bool AreCharactersMade();

	// Once a frame: hands what is made to the GPU, a few milliseconds' worth at a time. True once
	// all of it is there, so the next scene only has to place it.
	bool UpdateContent(Engine::Scene& scene);

	// 0..1 of UpdateContent.
	float GetContentProgress();

} // namespace Game::ManCat
