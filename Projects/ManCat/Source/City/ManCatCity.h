#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// Port Feline: an island city of brick and stone in the rain. Its models, lights and fires stand in
// Scenes/PortFeline.swimscene. Everything solid is an axis-aligned box there (a static Rigidbody):
// the game collides with them, grapples to their top edges and the rain stops at their roofs.
namespace ManCat
{

	struct Box
	{
		glm::vec3 Min{ 0.0f };
		glm::vec3 Max{ 0.0f };

		glm::vec3 Centre() const { return 0.5f * (Min + Max); }
		glm::vec3 Half() const { return 0.5f * (Max - Min); }
	};

	struct Arena
	{
		std::string Name;
		glm::vec3 Centre{ 0.0f }; // On the floor.
		float Radius = 14.0f;
		int Thugs = 3;
		int BatThugs = 2;
		int Ninjas = 0;
		std::vector<glm::vec3> Chairs;
		std::string Ambience; // Loop file in Audio/ManCat, without its ending.
	};

	struct Perch
	{
		glm::vec3 Position{ 0.0f }; // Where the feet go.
		float Yaw = 0.0f;			// Facing (radians, 0 = -Z).
	};

	// The city of a level as the game reckons with it (CityScene.h reads it from the scene).
	struct CityData
	{
		std::vector<Box> Solids;
		std::vector<Arena> Arenas;
		std::vector<Perch> Perches;
		Perch Start;
		Perch MenuPerch;
		float Barrier = 420.0f; // Metres from the middle: as far as he can glide.
		// Rain occlusion: the highest roof per cell.
		glm::vec2 OcclusionOrigin{ 0.0f };
		float OcclusionCell = 2.0f;
		std::uint32_t OcclusionSize = 0;
		std::vector<float> Occlusion;
	};

	inline constexpr float SeaLevel = -2.6f;

	// The city of the level that is loaded, with its fights in it (CityScene.h). Main thread.
	std::shared_ptr<const CityData> PrepareCity();

	// The highest roof per cell, again, after Solids has changed.
	void FindRoofs(CityData& city);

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

} // namespace ManCat
