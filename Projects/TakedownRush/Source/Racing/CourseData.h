#pragma once

#include "Racing/Byways.h"
#include "Racing/RaceTypes.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// What a race has to know of a course besides its road: how high the land is, what is solid, what
// moves and which models show all of it. TakedownRushBaker works it out from the course's scene
// (Tools/Bake/Places.cpp) and writes a file for each way round, Assets/Courses/<place>/<route>.course.
namespace TakedownRush
{

	// How many pictures the materials that move have, shown one after another: the big screens, the
	// arrows in the bends, the crowds ("Materials/<place>/Screen 1.swimmat" and on).
	inline constexpr int ScreenFrames = 16;
	inline constexpr int ArrowFrames = 8;
	inline constexpr int CrowdFrames = 8;

	// How something turns or travels.
	struct SceneryMotion
	{
		std::string Name;
		glm::vec3 At{ 0.0f };
		float Yaw = 0.0f;
		glm::vec3 Axis{ 0, 1, 0 }; // Turns about this...
		float Spin = 0.0f;		   // ...so fast (rad/s).
		std::vector<glm::vec3> Path; // Or goes along these points,
		bool Closed = false;	   // round and round, or from end to end and again.
		float Speed = 0.0f;		   // m/s.
		int Count = 1;			   // This many, one behind the other,
		float Gap = 0.0f;		   // this far apart.
		float Lift = 0.0f;		   // Above its path.
		float Bob = 0.0f;		   // Rises and falls by this much.
		bool Upright = false;	   // Never tilts with the path.
		// Part of a stunt's show (Tools/Bake/Generators/SetPieces.cpp): at Path[k] at Begin + k * Step seconds, 0 being
		// the player's take-off, and out of sight before and after. Gap is then in seconds, and
		// the second one of Count is another Lag behind the first.
		int Cue = -1;
		float Begin = 0.0f;
		float Step = 0.0f;
		float Lag = 0.0f;
		bool Fixed = false;			  // Keeps Yaw instead of facing along its path...
		glm::vec3 Facing{ 0.0f };	  // ...or keeps facing this way (but tilts).
		std::vector<float> Turns;	  // Radians about Axis at each point of Path.
	};

	// Water, fire, snow: thrown up in a stunt's show.
	struct SceneryBurst
	{
		enum What
		{
			Splash,
			Snow,
			Steam,
			Smoke, // In Color.
			Dust,
			Fire,
			Blast,
			Sparks,
			Firework,
			// Only heard:
			Roar,
			Rumble,
			Horn,
			Jet,
		};

		int Cue = 0;
		float At = 0.0f; // Seconds after the take-off.
		What Kind = Splash;
		glm::vec3 Position{ 0.0f };
		glm::vec3 Velocity{ 0.0f };
		float Size = 1.0f;
		glm::vec3 Color{ 1.0f };
	};

	// The ground on a grid. Two triangles to a square, split from its low to its high corner: the
	// same that are drawn, so that nothing stands off the ground.
	struct LandHeights
	{
		glm::vec2 Origin{ 0.0f };
		float Cell = 8.0f;
		int Width = 0;
		int Height = 0;
		std::vector<float> Values;

		float At(float x, float z) const;

		glm::vec2 Size() const { return glm::vec2(static_cast<float>(Width - 1), static_cast<float>(Height - 1)) * Cell; }
	};

	struct CourseData
	{
		// A model file shown whole, a set piece at its jump.
		struct Model
		{
			std::string File;
			glm::vec3 At{ 0.0f };
			float Yaw = 0.0f;
		};

		// A model of a folder of them on its way.
		struct Mover
		{
			SceneryMotion What; // Its path is Line.
			std::string File;
			std::string Node;
			std::vector<glm::vec3> Line;
			std::vector<float> Along; // How far along it each point is.
		};

		struct Lamp
		{
			glm::vec3 Position{ 0.0f };
			glm::vec3 Color{ 1.0f };
			float Intensity = 0.0f;
			float Range = 0.0f;
		};

		struct Parked
		{
			glm::vec3 Position{ 0.0f };
			float Yaw = 0.0f;
			BodyStyle Style = BodyStyle::Sedan;
			int Paint = 0;
		};

		struct Collider
		{
			glm::vec3 Centre{ 0.0f };
			glm::vec3 Half{ 0.0f };		   // A box...
			std::vector<glm::vec3> Points; // ...or, with points, their hull.
			std::uint32_t Layer = 0;
			std::uint64_t Tag = 0;
			bool Wall = false;
		};

		std::uint64_t Design = 0; // HashDesign of the course it was made from,
		std::uint64_t Road = 0;	  // and HashRoad.
		std::string Place;		  // Its folder in Models, Materials and Textures.
		LandHeights Land;
		bool HasSea = false;
		float SeaLevel = -1e9f;
		float SeaWaves = 0.0f;
		// How high whatever keeps the rain off is, for the weather.
		glm::vec2 RoofOrigin{ 0.0f };
		float RoofCell = 4.0f;
		int RoofSize = 0;
		std::vector<float> Roofs;
		std::vector<Model> Models;
		std::vector<Mover> Movers;
		std::vector<SceneryBurst> Bursts;
		std::vector<Lamp> Lamps;
		std::vector<Parked> ParkedCars;
		std::vector<Collider> Colliders;
		std::vector<glm::vec4> Fires;  // What burns all race long: xyz and how high.
		std::vector<glm::vec4> Places; // The sawmills, motels, piers: xyz and yaw, for pictures.
	};

	// How many lamps a race may have lit.
	constexpr int MostLamps(bool night) { return night ? 260 : 90; }

	std::vector<std::byte> WriteCourseData(const CourseData& data);

	// Throws std::runtime_error for a file of another version, or a broken one.
	CourseData ReadCourseData(std::span<const std::byte> bytes);

	// Its Design alone; 0 when it is no such file.
	std::uint64_t GetMadeFrom(std::span<const std::byte> bytes);

	// Of everything a course's models are made from; the light and the sky are not.
	std::uint64_t HashDesign(const CourseDesign& design);

	// Of what makes the road itself: where that differs, cars would not drive on what they see.
	std::uint64_t HashRoad(const CourseDesign& design);

	// "SunsetBoulevard" of 0_sunset_boulevard.swimscene, the same for every way round it.
	std::string GetPlaceName(const CourseDesign& design);

	// In the Assets folder. `route`: 0 the course as it is written.
	std::string GetCourseDataPath(const CourseDesign& design, int route);

} // namespace TakedownRush
