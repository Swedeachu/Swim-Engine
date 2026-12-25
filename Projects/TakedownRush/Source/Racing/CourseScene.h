#pragma once

#include "Racing/CourseFile.h"

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <memory>
#include <string>
#include <vector>

// A course as a scene of the project (Scenes, Docs/TakedownRushTracks.md):
// an entity with the road's spline, what belongs to the road under it, the waters, hills,
// landmarks and signs beside it, and three scene settings. Everything here is data; the
// generators (Track, TrackScenery) work from the CourseDesign that is read from it.
namespace Engine
{
	class SceneDocument;
}

namespace TakedownRush
{

	// The things in a gap and the landmarks have names of their own where they are made
	// (SetPieces.cpp and SceneryLandmarks.cpp in Tools/Bake/Generators); these are the ones there are.
	enum class JumpPiece : std::uint8_t
	{
		None, Airliner, Avalanche, Circus, Dragon, FilmSet, Inferno, Kraken, Saws, Shark, Train,
	};

	enum class LandmarkKind : std::uint8_t
	{
		Arch, Balloon, Blimp, CableCar, Castle, Church, Dragon, FerrisWheel, FireRing, FireTower, GantryCrane, GasStation, Helicopter,
		Lighthouse, Obelisk, Pagoda, Plane, Refinery, Sawmill, Sharks, Ship, Stadium, Tower, Train, Turbine, WaterTower, Windmill, Yacht,
	};

	enum class RoadSide : std::uint8_t
	{
		Both, Left, Right,
	};

	enum class FilmSide : std::uint8_t
	{
		Left, Right,
	};

	// With a closed Spline of the shape Corners on the same entity. Heights are the points'.
	struct RaceCourse
	{
		std::string Name = "New Course";
		std::string Region;
		std::string RouteName = "Classic";
		int LanesPerSide = 2;
		float LaneWidth = 4.2f;
		float Start = 0.5f; // Places are point numbers of the spline.
		float Photo = 0.0f; // Metres.
		std::string TunnelName;
	};

	// Under the course; under a side road At is 0 to 1 along that road (SideRoadJump).
	struct RaceJump
	{
		float At = 0.0f;
		float Height = 3.4f;
		float Gap = 0.0f;
		JumpPiece Piece = JumpPiece::None;
		std::string Title;
		FilmSide Camera = FilmSide::Right;
		glm::vec3 Film{ 13.0f, 2.2f, 1.0f };
	};

	struct SideRoadJump : RaceJump
	{
		SideRoadJump() { At = 0.5f; }
	};

	struct RaceTunnel
	{
		float From = 0.0f;
		float To = 1.0f;
	};

	// With a Spline: the points it goes by between leaving and joining the course.
	struct RaceShortcut
	{
		float From = 0.0f;
		float To = 1.0f;
		bool Covered = false;
		WayStyle Style = WayStyle::Street;
		bool HasJump = false;
		float JumpAlong = 0.5f;
	};

	// Like a shortcut, but shut unless a route races it.
	struct RaceSideRoad
	{
		float From = 0.0f;
		bool Joins = true; // Else it runs off into the distance.
		float To = 1.0f;
		float Radius = 80.0f;
	};

	struct RaceRoute
	{
		std::string Title = "Alternate";
		std::vector<Engine::EntityRef> Roads; // Side roads.
	};

	struct RaceZone
	{
		float From = 0.0f;
		float To = 1.0f;
		RoadSide Side = RoadSide::Both;
		ZoneKind Kind = ZoneKind::Open;
	};

	// With a Spline: closed it is a lake or sea, open a river of the spline's width.
	struct RaceWater
	{
		bool Wet = true;
		float Bank = 20.0f;
		float Depth = 6.0f;
		float Waves = 0.0f;
	};

	struct RaceHill
	{
		float Radius = 100.0f;
		float Height = 30.0f;
		float Steep = 0.0f;
	};

	// With a Spline it goes along it.
	struct RaceLandmark
	{
		LandmarkKind Kind = LandmarkKind::Tower;
		float Size = 1.0f;
		float Speed = 0.0f;
	};

	enum class SpotKind : std::uint8_t
	{
		Billboard, // To smash.
		Takedown,  // Where a takedown counts extra.
	};

	struct RaceSpot
	{
		SpotKind Kind = SpotKind::Billboard;
		std::string Title; // Of a takedown spot.
	};

	// --- Settings of the scene.

	struct CourseLook
	{
		bool Night = false;
		float Rain = 0.0f;
		float Snow = 0.0f;
		glm::vec3 SkyZenith{ 0.1f, 0.3f, 0.8f };
		glm::vec3 SkyHorizon{ 0.6f, 0.7f, 0.9f };
		glm::vec3 SunColor{ 10.0f, 9.0f, 8.0f };
		float SunElevation = 30.0f;
		float SunAzimuth = 0.0f;
		float SunStrength = 1.0f;
		float Fill = 1.0f;
		glm::vec3 Haze{ 0.6f, 0.7f, 0.8f };
		float HazeDensity = 0.001f;
		glm::vec3 Ground{ 0.5f };
		glm::vec3 Wall{ 0.5f };
		glm::vec3 Accent{ 0.5f };
		float Exposure = 0.0f;
		float Saturation = 1.0f;
		float Clouds = 0.4f;
		float Temperature = 0.0f;
	};

	struct CourseLand
	{
		Scenery Kind = Scenery::City;
		std::uint32_t Seed = 1;
		CourseRelief Relief;
	};

	// The event this course is driven with when nobody chose another (Play in the editor, the
	// console's racing_race). The menu's own choices go before them.
	struct RaceRules
	{
		int Laps = 3;
		int Opponents = 5;
		int TakedownTarget = 10;
		float Traffic = 1.0f;
	};

	void RegisterCourseTypes(Engine::TypeRegistry& types);

	// The course in a scene. Null with `error` when there is none or it cannot be built.
	std::unique_ptr<CourseDesign> ReadCourse(const Engine::SceneDocument& document, std::string& error);

	RaceRules ReadRules(const Engine::SceneDocument& document);

	// The other way: how the first scenes were made (TakedownRushTools convert).
	Engine::SceneDocument WriteCourse(const CourseDesign& course);

	// Whether the scene has a course in it at all.
	bool HasCourse(const Engine::SceneDocument& document);

} // namespace TakedownRush
