#pragma once

#include "Game/Racing/Track.h"

#include <filesystem>
#include <string>
#include <vector>

// A course as it is drawn: Assets/Racing/Tracks/<n>_<name>.json. Everything about a course is in
// its file (docs/TakedownRushTracks.md explains the fields), and racing_reload reads them again.
//
// Places on the road are written as corner numbers: 3 is the third corner's middle (from 0), 3.5
// half way from there to the next one. Coordinates are metres, x east, z south.
namespace Game::Racing
{

	struct CourseCorner
	{
		glm::vec2 At{ 0.0f };
		float Height = 0.0f;
		float Radius = 100.0f;
	};

	struct CourseJump
	{
		float At = 0.0f;
		float Height = 3.4f;
		float Gap = 0.0f; // Metres of missing road behind the lip (over a train, a pool, a gorge); 0 none.
		std::string Piece;	 // What happens in the gap (SetPieces.cpp)...
		std::string Name;	 // ...and what it is called.
		int Camera = 1;		 // The side the flight is filmed from: 1 right, -1 left,
		glm::vec3 Film{ 13.0f, 2.2f, 1.0f }; // how far past the gap's middle, how high, and how high it looks.
	};

	struct CourseTunnel
	{
		float From = 0.0f;
		float To = 0.0f;
	};

	struct CourseShortcut
	{
		float From = 0.0f;
		float To = 0.0f;
		std::vector<glm::vec2> Via;
		bool Covered = false;
		float Jump = -1.0f; // 0..1 along it; below 0 none.
		WayStyle Style = WayStyle::Street;
	};

	// Where a takedown counts extra: a point at the edge of the main road.
	struct CourseTarget
	{
		glm::vec2 At{ 0.0f };
		std::string Name;
	};

	// A road that is there but not part of this race, closed by a wall of moving arrows: a side
	// street, or the way another route takes.
	struct CourseRoad
	{
		float From = 0.0f;
		float To = -1.0f; // Below 0: it runs off into the distance.
		std::vector<glm::vec2> Via;
		float Radius = 80.0f;
		std::vector<CourseJump> Jumps; // When it is raced on. At: 0..1 along it.
	};

	// Another way round the same course: some of the shut roads are raced on, and what they pass
	// by is shut instead.
	struct CourseRoute
	{
		std::string Name;
		std::vector<int> Roads;
	};

	enum class ZoneKind : std::uint8_t
	{
		None,
		Open,	 // Nothing tall: a view.
		Dense,	 // Taller and closer.
		Park,	 // Lawns, trees and paths, the town behind it.
		Plaza,	 // Screens and neon everywhere.
		Cliff,	 // A rock face along the road.
		Village, // Houses close to the road.
		Woods,	 // Thick trees.
		Works,	 // Yards: containers, tanks, sheds.
	};

	struct CourseZone
	{
		float From = 0.0f;
		float To = 0.0f;
		int Side = 0; // -1 left, 1 right, 0 both.
		ZoneKind Kind = ZoneKind::None;
	};

	// A river, canal or gorge along points, or (Area) a sea or basin inside them.
	struct CourseWater
	{
		std::vector<glm::vec3> Points; // x, level, z.
		bool Area = false;
		bool Wet = true;
		float Width = 30.0f;
		float Bank = 20.0f; // How far the ground takes to come up again.
		float Depth = 6.0f;
		float Waves = 0.0f; // Of open sea: metres from the calm level to the top of a big one; the engine's ocean draws it.
	};

	struct CourseHill
	{
		glm::vec2 At{ 0.0f };
		float Radius = 100.0f;
		float Height = 30.0f;
		float Steep = 0.0f; // 0 a round hill, 1 a table mountain with cliffs.
	};

	struct CourseLandmark
	{
		std::string Kind;
		glm::vec2 At{ 0.0f };
		float Yaw = 0.0f; // Degrees.
		float Size = 1.0f;
		std::vector<glm::vec3> Path; // For the ones that go somewhere (x, height, z).
		float Speed = 0.0f;
	};

	// The land around the road, metres.
	struct CourseRelief
	{
		float Rough = 2.0f;	  // Small ups and downs beside the road.
		float Rise = 0.0f;	  // How much higher the land is far from the road.
		float From = 60.0f;	  // It starts to rise here...
		float To = 400.0f;	  // ...and is up here.
		float Horizon = 60.0f; // The range on the horizon.
		float Sharp = 0.3f;	  // 0 rolling, 1 peaks.
	};

	struct CourseDesign
	{
		std::string Name;
		std::string Region;
		std::string File;
		TrackTheme Theme{}; // Its strings point into this struct.
		float Start = 0.5f;
		float Photo = 0.0f; // Metres along it where its picture is taken (racing_tour <n> <folder> photo).
		std::vector<CourseCorner> Corners;
		std::vector<CourseJump> Jumps;
		std::vector<CourseTunnel> Tunnels;
		std::string TunnelName; // In lights over the way in.
		std::vector<CourseShortcut> Shortcuts;
		std::vector<CourseRoad> Roads;
		std::vector<CourseRoute> Routes; // The other ones; the course as it is written is route 0.
		std::string RouteName = "Classic";
		std::vector<CourseZone> Zones;
		std::vector<CourseWater> Waters;
		std::vector<CourseHill> Hills;
		std::vector<CourseLandmark> Landmarks;
		CourseRelief Relief;
		std::vector<glm::vec2> Boards; // Billboards to smash: points on the roads.
		std::vector<CourseTarget> Targets;
	};

	// The course for an index: its number, plus TrackCount for every route after the first. The
	// files are read the first time one is asked for.
	const CourseDesign& GetCourse(int index);

	int GetRouteCount(int course);

	// Reads the files again. A file that does not read keeps the course as it was; what was wrong
	// is returned (empty: all fine). Not while a course is being made.
	std::string ReloadCourses();

	std::filesystem::path CourseFolder();

	// Metres from the edge of the nearest water or gorge (inside it negative), and how high its
	// surface (or, dry, its floor) is there. `which`: the one of course.Waters. 1e9 without any.
	float WaterDistance(const CourseDesign& course, float x, float z, float* level = nullptr, int* which = nullptr);

	// The zone at a corner number on one side (-1 left, 1 right).
	ZoneKind ZoneAt(const CourseDesign& course, float corner, float side);

} // namespace Game::Racing
