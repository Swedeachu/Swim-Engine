#pragma once

#include "Racing/CourseData.h"
#include "Racing/Track.h"
#include "Tools/Bake/Generators/SceneryProps.h"
#include "Tools/Bake/Generators/SceneryTextures.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Turns a Track into a place to race: the road and its painted lines, barriers, tunnels, terrain
// shaped around the road, the sea, and each environment's buildings, trees and street furniture,
// plus the static colliders (road slabs, tall invisible walls, a safety floor).
namespace TakedownRush
{

	// What a course's meshes are made of; one material file each (Places.cpp).
	enum CourseMaterial : std::size_t
	{
		MatRoad,
		MatBranch,
		MatGround, // Three: primary, secondary, steep.
		MatConcrete = MatGround + 3,
		MatTunnel,
		MatFacade,
		MatRock,
		MatProps,
		MatFoliage,
		MatSigns,
		MatRiver,
		MatSea,
		MatScreens, // Shown by their first picture; the game goes through the others.
		MatArrows,
		MatPeople,
		MatWays, // The ground of each shortcut that is no street, by WayStyle.
		MatCount = MatWays + 8,
	};

	struct SceneryStats
	{
		int Meshes = 0;
		int Triangles = 0;
		int Bodies = 0;
		int Lights = 0;
		int Props = 0;
	};

	class CourseMaker
	{

	  public:

		enum class Part
		{
			Place, // What every way round it shares...
			Route, // ...and what belongs to one of them: the roads, signs and shows.
		};

		// A mesh of a model file, in that file's own space.
		struct Shape
		{
			std::string Model; // "Dressing", "Landmarks/Castle".
			std::string Name;
			UvMesh Uv; // One of the two.
			FlatMesh Flat;
			std::size_t Material = MatRoad;
			bool Moves = false; // One of the movers, about its own origin.
		};

		// A model that stands somewhere: an entity of the place's scene.
		struct Stood
		{
			std::string Model;
			glm::vec3 At{ 0.0f };
			float Yaw = 0.0f;
			float Scale = 1.0f;
			int Landmark = -1; // Which one of the course's it is.
			std::vector<CourseData::Lamp> Lamps; // From At, unturned.
		};

		// Everything. For a Route the place it is in, made before, and its land.
		void Make(const Track& track, Part part, const CourseMaker* place = nullptr);

		// The other ways round, before Make(Place): nothing may stand in their way either.
		void SetOthers(std::vector<const Track*> tracks) { others = std::move(tracks); }

		// Only the terrain, for tools that inspect the ground.
		void BuildTerrain(const Track& track);

		// Makes a route and notes as Faults what stands in its road or in something else: its own
		// things and those of the place around it.
		void Inspect(const Track& track, const CourseMaker& place);

		const std::vector<std::string>& GetFaults() const { return faults; }

		const std::vector<Shape>& GetShapes() const { return shapes; }

		std::vector<Shape>& GetShapes() { return shapes; }

		const std::vector<Stood>& GetStood() const { return stood; }

		// All but its Models, and Movers whose File is a model's name, without folder and ending.
		const CourseData& GetData() const { return data; }

		const SceneryStats& GetStats() const { return stats; }

		// Terrain height (the ground off the road) at a point.
		float GroundHeight(float x, float z) const { return land->At(x, z); }

		// In water, or closer to it than `margin`.
		bool InWater(float x, float z, float margin = 0.0f) const;

		const LandHeights& GetLand() const { return *land; }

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
		void AddLand(const std::function<void(const char* name, UvMesh& mesh, int ground)>& add, float tile, float chunkSize) const;
		void AddWater(const std::function<void(const char* name, UvMesh& mesh)>& add) const;
		// Above 0 where the second ground lies (snow, beach, lawns). off: metres from the road.
		float SecondGround(const glm::vec3& p, const glm::vec3& normal, float off) const;
		const Cell& CellAt(float x, float z) const;
		void Check();

		std::vector<Shape> shapes;
		std::vector<Stood> stood;
		CourseData data;
		std::vector<const Track*> others;
		std::vector<glm::vec3> taken; // Where the place's props stand: x, z, radius.

		const Track* track = nullptr;
		Scenery kind = Scenery::City;
		// The distance field over the terrain.
		std::vector<Cell> field;
		LandHeights own;
		const LandHeights* land = &own; // Of a route: its place's.
		std::vector<float>& heights = own.Values;
		glm::vec2 fieldOrigin{ 0.0f };
		float fieldCell = 8.0f;
		int fieldW = 0;
		int fieldH = 0;
		bool hasSea = false;
		float seaLevel = -1e9f;
		float seaWaves = 0.0f;
		SceneryStats stats;
		std::vector<std::string> faults;

	  public:

		CourseMaker() = default;
		CourseMaker(const CourseMaker&) = delete; // `land` points into it.
		CourseMaker& operator=(const CourseMaker&) = delete;
	};

	// A place with all its ways round, made as the baker makes it.
	struct CoursePlace
	{
		explicit CoursePlace(int place); // 0 to TrackCount - 1.

		std::vector<std::unique_ptr<Track>> Tracks; // By route.
		CourseMaker Shared;
	};

	// A prop's meshes, standing on the origin.
	std::vector<CourseMaker::Shape> MakeProp(const PropModel& prop);

	struct ThemeGround
	{
		GroundKind Primary;
		GroundKind Secondary;
		GroundKind Steep;
		glm::vec3 Tint{ 1.0f };
		float Tile = 8.0f;
	};

	ThemeGround GroundFor(const TrackTheme& theme);

	inline constexpr float RoadRepeat = 24.0f; // Metres of road per texture repeat.

} // namespace TakedownRush
