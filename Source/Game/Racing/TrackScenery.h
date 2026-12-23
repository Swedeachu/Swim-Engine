#pragma once

#include "Engine/Systems/Physics/PhysicsHandles.h"
#include "Game/Racing/Byways.h"
#include "Game/Racing/RacingContent.h"
#include "Game/Racing/Track.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	class PhysicsWorld;
	struct RenderServices;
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
		TrackScenery();
		~TrackScenery();
		TrackScenery(TrackScenery&&) noexcept;
		TrackScenery& operator=(TrackScenery&&) noexcept;

		// A course is made in three parts, so that nothing stands still while it loads:
		// everything that is worked out (textures with their mips, meshes, where the lights,
		// parked cars and colliders go), on any thread and on helper threads of its own...
		// `textures`: the folder of the detail images. `visuals`: false without a renderer.
		void Prepare(const Track& track, int trackIndex, bool visuals, const std::filesystem::path& textures, const std::atomic<bool>* cancelled = nullptr);

		// ...then handing it to the renderer, for at most about `seconds` at a time on the main
		// thread (true once that is done; it is drawn once IsResident)...
		bool Register(Engine::RenderServices& render, double seconds);

		bool IsResident(Engine::RenderServices& render) const;

		// ...and the entities and colliders of a scene. A course may go into one scene after
		// another (Destroy in between).
		void Spawn(Engine::Scene& scene);

		// The same for at most about `seconds` a call, behind a loading screen (true once all of it is there).
		bool Spawn(Engine::Scene& scene, double seconds);

		// All of it at once.
		void Build(Engine::Scene& scene, const Track& track, int trackIndex);

		// Its entities and colliders; the course itself stays ready.
		void Destroy(Engine::Scene& scene);

		// Once a frame while it is spawned: the screens, signs and everything else that moves.
		void Animate(Engine::Scene& scene, float dt);

		// A stunt's show: `seconds` since the player's take-off (negative while they are on their
		// way). It is over, and out of sight, when nobody has asked for it since the last Animate.
		void Show(int stunt, float seconds);

		// When the first of a stunt's show starts to move: seconds, 0 being the take-off.
		float ShowStart(int stunt) const;

		// What the shows threw up since the last call.
		std::vector<struct SceneryBurst> TakeBursts();

		// The things to smash and the takedown spots. A thing's number is its index.
		const CourseExtras& Extras() const { return extras; }

		void SetBroken(Engine::Scene& scene, int thing, bool broken);

		// What they break into (none without a renderer).
		MeshHandle PieceMesh(int piece) const;

		// Gives the renderer's copy of it back.
		void Unregister(Engine::RenderServices& render);

		// Terrain height (the ground off the road) at a point.
		float GroundHeight(float x, float z) const;

		// In water, or closer to it than `margin`.
		bool InWater(float x, float z, float margin = 0.0f) const;

		// Only the terrain (no scene, no meshes): for tools that inspect the ground.
		void BuildTerrain(const Track& t);

		glm::vec2 FieldOrigin() const { return fieldOrigin; }

		glm::vec2 FieldSize() const { return glm::vec2(static_cast<float>(fieldW - 1), static_cast<float>(fieldH - 1)) * fieldCell; }

		bool HasSea() const { return hasSea; }

		float SeaLevel() const { return seaLevel; }

		// Height of its big waves; 0 where it is a flat sheet (CourseWater::Waves).
		float SeaWaves() const { return seaWaves; }

		// The flat sheet: what shows of a sea with waves where the ocean is not drawn (path tracing).
		entt::entity SeaSheet() const { return seaSheet; }

		// Weather occlusion field: road and ground heights, tunnel roofs.
		const std::vector<float>& Occlusion() const { return occlusion; }

		glm::vec2 OcclusionOrigin() const { return occlusionOrigin; }

		float OcclusionCell() const { return occlusionCell; }

		int OcclusionSize() const { return occlusionSize; }

		const SceneryStats& Stats() const { return stats; }

		// Everything worked out and nothing painted: for the checks. Faults: what stands in the road.
		void Inspect(const Track& t);

		const std::vector<std::string>& Faults() const { return faults; }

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
		// The land's mesh by ground (primary, secondary, rock), and everything wet.
		void AddLand(const std::function<void(const char* name, class UvMesh& mesh, int ground)>& add, float tile, float chunkSize) const;
		void AddWater(const std::function<void(const char* name, class UvMesh& mesh)>& add) const;
		// Above 0 where the second ground lies (snow, beach, lawns). off: metres from the road.
		float SecondGround(const glm::vec3& p, const glm::vec3& normal, float off) const;
		const Cell& CellAt(float x, float z) const;

		struct Content;
		std::unique_ptr<Content> content;
		std::vector<entt::entity> entities;
		std::array<std::size_t, 5> spawned{}; // How far Spawn has got: meshes, movers, parked cars, lamps, colliders.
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
		float seaWaves = 0.0f;
		entt::entity seaSheet = entt::null;
		std::vector<float> occlusion;
		glm::vec2 occlusionOrigin{ 0.0f };
		float occlusionCell = 4.0f;
		int occlusionSize = 0;
		SceneryStats stats;
		CourseExtras extras;
		bool inspecting = false;
		std::vector<std::string> faults;
		std::uint32_t propMaterial = 0;
	};

	// The land of a theme and the materials of its props, foliage and rock, for a scene with no course
	// (the loading screen). Any thread.
	std::vector<PreparedMaterial> PrepareLandscape(const std::string& prefix, const TrackTheme& theme);

} // namespace Game::Racing
