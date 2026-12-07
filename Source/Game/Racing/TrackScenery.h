#pragma once

#include "Engine/Systems/Physics/PhysicsHandles.h"
#include "Game/Racing/Track.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Engine
{
	class Scene;
	class PhysicsWorld;
} // namespace Engine

// Turns a Track into a place to race: the road and its painted lines, barriers, tunnels,
// terrain shaped around the road, the sea, and each environment's buildings, trees and
// street furniture, plus the static colliders (road slabs, tall invisible walls, a safety
// floor). Everything is merged into a few hundred chunk meshes on one palette and a
// handful of tiled textures, the way the PS2-era racers did it.
namespace Game::Racing
{

	// Collision layers of the racing scene.
	namespace RaceLayers
	{
		inline constexpr std::uint32_t Road = 1u << 1;
		inline constexpr std::uint32_t Wall = 1u << 2;
		inline constexpr std::uint32_t Car = 1u << 3;
		inline constexpr std::uint32_t Traffic = 1u << 4;
		inline constexpr std::uint32_t Debris = 1u << 5;
		inline constexpr std::uint32_t Floor = 1u << 6;
		inline constexpr std::uint32_t Solid = Road | Wall | Floor;
	} // namespace RaceLayers

	// Physics user data tags (upper bits; the low bits carry an index).
	namespace RaceTags
	{
		inline constexpr std::uint64_t Road = 1ull << 40;
		inline constexpr std::uint64_t Wall = 2ull << 40;
		inline constexpr std::uint64_t Car = 3ull << 40;
		inline constexpr std::uint64_t Traffic = 4ull << 40;
		inline constexpr std::uint64_t Debris = 5ull << 40;
		inline constexpr std::uint64_t Floor = 6ull << 40;
		inline constexpr std::uint64_t Mask = 0xffull << 40;
	} // namespace RaceTags

	struct SceneryStats
	{
		int Meshes = 0;
		int Triangles = 0;
		int Bodies = 0;
		int Lights = 0;
		int Props = 0;
	};

	class TrackScenery
	{

	  public:
		void Build(Engine::Scene& scene, const Track& track, int trackIndex);

		void Destroy(Engine::Scene& scene);

		// Terrain height (the ground off the road) at a point.
		float GroundHeight(float x, float z) const;

		// Only the terrain (no scene, no meshes): for tools that inspect the ground.
		void BuildTerrain(const Track& t);

		glm::vec2 FieldOrigin() const { return fieldOrigin; }

		glm::vec2 FieldSize() const { return glm::vec2(static_cast<float>(fieldW - 1), static_cast<float>(fieldH - 1)) * fieldCell; }

		bool HasSea() const { return hasSea; }

		float SeaLevel() const { return seaLevel; }

		// Weather occlusion field: road and ground heights, tunnel roofs.
		const std::vector<float>& Occlusion() const { return occlusion; }

		glm::vec2 OcclusionOrigin() const { return occlusionOrigin; }

		float OcclusionCell() const { return occlusionCell; }

		int OcclusionSize() const { return occlusionSize; }

		const SceneryStats& Stats() const { return stats; }

		// The palette material for car-sized loose props (cones, debris).
		std::uint32_t PropMaterial() const { return propMaterial; }

	  private:
		struct Cell
		{
			float Distance = 1e9f; // To the nearest road centre (m, horizontal).
			float RoadHeight = 0.0f;
			float HalfWidth = 9.0f;
			float Cover = 0.0f; // 0..1 how deep inside a tunnel.
			std::int32_t Sample = -1;
		};

		void BuildField(const Track& track);
		// base: the road height the ground is built up from (the nearest road's near it, smoothed further out).
		float NaturalHeight(float x, float z, const Cell& cell, float base) const;
		const Cell& CellAt(float x, float z) const;

		std::vector<entt::entity> entities;
		std::vector<Engine::BodyHandle> bodies;
		std::vector<Engine::ShapeHandle> shapes;
		Engine::PhysicsMaterialHandle physicsMaterial{};
		Engine::PhysicsMaterialHandle wallMaterial{};

		const Track* track = nullptr;
		Scenery kind = Scenery::City;
		// The distance field over the terrain.
		std::vector<Cell> field;
		std::vector<float> heights; // Terrain heights per field vertex.
		glm::vec2 fieldOrigin{ 0.0f };
		float fieldCell = 8.0f;
		int fieldW = 0;
		int fieldH = 0;
		bool hasSea = false;
		float seaLevel = -1e9f;
		std::vector<float> occlusion;
		glm::vec2 occlusionOrigin{ 0.0f };
		float occlusionCell = 4.0f;
		int occlusionSize = 0;
		SceneryStats stats;
		std::uint32_t propMaterial = 0;
	};

} // namespace Game::Racing
