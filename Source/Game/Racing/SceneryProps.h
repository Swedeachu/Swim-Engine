#pragma once

#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/Track.h"
#include "Game/Racing/UvMesh.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <vector>

// The environments' props, modelled from boxes, cones and lathes on the environment
// palette (and the facade atlas for buildings), and the rules that scatter them along each
// theme's roads.
namespace Game::Racing
{

	// Swatches of the environment palette (a separate 64 x 64 texture per track).
	enum EnvSwatch : int
	{
		EnvTrunk = 0,
		EnvLeaf,
		EnvLeafDark,
		EnvLeafLight,
		EnvPalmLeaf,
		EnvBlossom,
		EnvCactus,
		EnvRock,
		EnvRockDark,
		EnvSnow,
		EnvSand,
		EnvRoofTerracotta,
		EnvRoofDark,
		EnvRoofGreen,
		EnvStucco,
		EnvWood,
		EnvWoodDark,
		EnvMetal,
		EnvMetalDark,
		EnvRust,
		EnvRustDark,
		EnvConcrete,
		EnvConcreteDark,
		EnvContainer0,
		EnvContainer1,
		EnvContainer2,
		EnvContainer3,
		EnvContainer4,
		EnvCraneYellow,
		EnvRedPaint,
		EnvWhitePaint,
		EnvBlackPaint,
		EnvGlassDark,
		EnvSignGreen,
		EnvSignBlue,
		EnvBillboard0,
		EnvBillboard1,
		EnvBillboard2,
		EnvBillboard3,
		EnvChevronYellow,
		EnvAccent,
		EnvThatch,
		EnvVine,
		EnvWater,
		EnvTire,
		EnvGround, // The colour of the land round here.
		EnvEarth,  // Trodden ground.
		EnvSharkSkin,
		EnvSharkDark,
		EnvSharkBelly,
		EnvFlesh,
		EnvTooth,
		EnvKraken,
		EnvKrakenDark,
		EnvAeroWhite, // Clean, glossy paint: aircraft, trains.
		EnvAeroGrey,
		EnvAeroRed,
		EnvAsphalt,
		// Emissive from here on, and far from the rest in the atlas: seen at a low angle from a long
		// way off, a surface is filtered across its neighbours too, and a road beside the lamps glowed.
		EnvLampHead = 128,
		EnvSodium,
		EnvLantern,
		EnvNeonPink,
		EnvNeonCyan,
		EnvNeonYellow,
		EnvFlame,
		EnvWindowWarm,
		EnvSignLight,
		EnvBeacon,
		EnvArrow, // The boards that say which way the road turns.
		EnvCount
	};

	struct EnvLook
	{
		glm::vec3 Color;
		float Roughness;
		float Metallic;
		glm::vec3 Emissive;
	};

	EnvLook EnvSwatchLook(int swatch, const TrackTheme& theme);

	// The environment palette atlas (EnvPaletteResolution square), grimy and weathered.
	PaletteImages MakeEnvPalette(const TrackTheme& theme);
	inline constexpr int EnvPaletteResolution = 1024;

	// Something that turns or travels: it is an entity of its own (TrackScenery::Animate).
	struct SceneryMover
	{
		std::string Name;
		FlatMesh Mesh; // Its front is -Z.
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
		// Part of a stunt's show (SetPieces.cpp): at Path[k] at Begin + k * Step seconds, 0 being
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

	// Points rounded into a line, about `step` metres apart.
	std::vector<glm::vec3> SmoothPath(const std::vector<glm::vec3>& points, bool closed, float step);

	// The top of a building beside the road.
	struct RoofSpot
	{
		glm::vec3 Top{ 0.0f };
		glm::vec3 Out{ 1.0f, 0.0f, 0.0f }; // To the road...
		glm::vec3 Along{ 0.0f, 0.0f, 1.0f }; // ...and along it.
		float HalfWidth = 0.0f; // Along the road.
		float HalfDepth = 0.0f;
		float Height = 0.0f;
		bool Front = false;   // In the row on the road.
		bool Stepped = false; // Narrower at the top than at the bottom.
	};

	// Where geometry goes while the props are scattered: by chunk, so each chunk is one mesh.
	// The flat walls of a building that is up: how far out they stand each way from its middle.
	struct WallLines
	{
		glm::vec3 At{ 0.0f };
		glm::mat3 R{ 1.0f };
		std::vector<float> Out[2]; // Along its x and its z.
	};

	struct PropSink
	{
		// Palette geometry (most props) and facade-textured geometry (building walls), and
		// rock-textured geometry (mesas, cliffs) for the given world point.
		std::function<FlatMesh&(const glm::vec3&)> Flat;
		std::function<UvMesh&(const glm::vec3&)> Facade;
		std::function<UvMesh&(const glm::vec3&)> Rock;
		// Cut-out foliage cards (SceneryTextures.h) and printed boards from the sign atlas.
		std::function<UvMesh&(const glm::vec3&)> Leaf;
		std::function<UvMesh&(const glm::vec3&)> Sign;
		// Cheering people (the crowd's own pictures).
		std::function<UvMesh&(const glm::vec3&)> Crowd;
		// Moving pictures on lamps (the screen atlas).
		std::function<UvMesh&(const glm::vec3&)> Screen;
		std::function<void(SceneryMover&&)> Move;
		std::vector<WallLines> Walls; // For the next building's: see OwnLine.
		std::vector<RoofSpot> Roofs; // Filled as the buildings are placed.
		std::vector<glm::vec4> Places; // The local places: xyz and yaw.
		std::function<void(const SceneryBurst&)> Burst;
		// A printed board with an advert.
		std::function<void(const glm::vec3& centre, const glm::vec3& facing, float halfWidth, float halfHeight, int ad)> Board;
		// The water's height at a point, or -1e9 where there is none.
		std::function<float(float x, float z)> WaterLevel;
		// Something is wrong with the course: for the checks.
		std::function<void(const std::string& what)> Fault;
		// A car standing at the roadside (position on the ground, yaw).
		std::function<void(const glm::vec3& position, float yaw)> Parked;
		// Something burning for good: xyz and how high.
		std::function<void(const glm::vec4& fire)> Fire;
		// A light (night lamps, lanterns, flares); returns false once the budget is spent.
		std::function<bool(const glm::vec3& position, const glm::vec3& color, float intensity, float range)> Light;
		// Ground height off the road.
		std::function<float(float x, float z)> Ground;
		// Free of every road: the point and a radius around it.
		std::function<bool(const glm::vec3& position, float radius)> Clear;
	};

	struct PropCounts
	{
		int Props = 0;
		int Lights = 0;
	};

	// What the course file places by name. Returns how many.
	int BuildLandmarks(const Track& track, PropSink& sink);

	// The shows at the stunt jumps. Returns how many.
	int BuildSetPieces(const Track& track, PropSink& sink);

	// Capitals in lit bars, as large as fits. The reader looks along `right` x `up`, reversed.
	void LampText(FlatMesh& mesh, const std::string& text, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& up, float width, float height, int swatch);

	// Scatters the theme's props along every path, the start gantry and corner chevrons.
	PropCounts ScatterProps(const Track& track, PropSink& sink, std::uint32_t seed);

	// Twenty-four metres of roadside for the moving loading screen: the road is at -X, the edge of the
	// pavement at x = 0. `variant` 0..RoadsideVariants - 1.
	inline constexpr int RoadsideVariants = 6;
	void BuildRoadside(Scenery kind, int variant, PropSink& sink);

	// A city's skyline along the rim of the land.
	void BuildBackdrop(const Track& track, PropSink& sink, const glm::vec2& origin, const glm::vec2& size);

	// Prop pieces the builder reuses (tunnel lamps, barrier posts).
	void PropLamp(FlatMesh& mesh, const glm::vec3& base, float yaw, float height, int headSwatch);

} // namespace Game::Racing
