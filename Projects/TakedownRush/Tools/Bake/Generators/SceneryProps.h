#pragma once

#include "Racing/Making.h"
#include "Racing/CourseData.h"
#include "Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <vector>

// The environments' props, modelled from boxes, cones and lathes on the environment
// palette (and the facade atlas for buildings), and the rules that scatter them along each
// theme's roads.
namespace TakedownRush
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
	struct SceneryMover : SceneryMotion
	{
		FlatMesh Mesh; // Its front is -Z.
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
		// A light (night lamps, lanterns, flares); returns false when there are too many already.
		std::function<bool(const glm::vec3& position, const glm::vec3& color, float intensity, float range)> Light;
		// Ground height off the road.
		std::function<float(float x, float z)> Ground;
		// Free of every road: the point and a radius around it.
		std::function<bool(const glm::vec3& position, float radius)> Clear;
		// What is built from here on is a model of its own that stands at `at`; "": of the course
		// again. `landmark`: which one of the course file's. Null: everything is one.
		std::function<void(const std::string& model, const glm::vec3& at, float yaw, int landmark)> Into;
		// One of the props that stand in many places (GetPropModels), its front along `yaw`. False when
		// there is no such model: then it is built where it stands. Null: all of them are.
		std::function<bool(const std::string& prop, const glm::vec3& at, float yaw, float scale)> Stand;
		std::vector<glm::vec3> Taken; // Where large things stand: x, z, radius.

		// Grounds laid out for something (x, z, half width, half depth and yaw): nothing else grows there.
		struct Plot
		{
			glm::vec3 At;
			glm::vec2 Half;
			float Yaw;
		};

		std::vector<Plot> Plots;
		std::vector<const Track*> Others; // The other ways round the same course.
	};

	// A prop there are many of, as a model of its own (Models/<place>/Props).
	struct PropModel
	{
		std::string Name;
		std::function<void(PropSink& sink, const glm::vec3& at)> Make; // Its front is -Z.
		int Variant = 0;
		bool Road = false; // Belongs to one way round, and is in its road's model.

		// No two trees grow alike: what they look like comes from where they are.
		glm::vec3 At() const { return { 37.0f * static_cast<float>(Variant), 0.0f, 91.0f * static_cast<float>(Variant) }; }
	};

	std::vector<PropModel> GetPropModels(const TrackTheme& theme);

	// The models of a course's landmarks, "" for those that only move. In their order.
	std::vector<std::string> GetLandmarkModels(const CourseDesign& design);

	struct PropCounts
	{
		int Props = 0;
		int Lights = 0;
	};

	// What the course file places by name. Returns how many.
	int BuildLandmarks(const Track& track, PropSink& sink);

	// The shows at the stunt jumps. Returns how many.
	int BuildSetPieces(const Track& track, PropSink& sink);

	// "Shark" of a jump's "shark".
	std::string GetSetPieceName(const std::string& piece);

	// The models of the jumps' shows, "SetPieces/Shark", in the order of the track's stunts.
	std::vector<std::string> GetSetPieceModels(const Track& track);

	// Capitals in lit bars, as large as fits. The reader looks along `right` x `up`, reversed.
	void LampText(FlatMesh& mesh, const std::string& text, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& up, float width, float height, int swatch);

	// Scatters the theme's props along every path (`place`: what every way round a course shares), and
	// builds the start gantry, the shows and the signs (`route`: of this one alone).
	PropCounts ScatterProps(const Track& track, PropSink& sink, std::uint32_t seed, bool place = true, bool route = true);

	// Twenty-four metres of roadside for the moving loading screen: the road is at -X, the edge of the
	// pavement at x = 0. `variant` 0..RoadsideVariants - 1.
	inline constexpr int RoadsideVariants = 6;
	void BuildRoadside(Scenery kind, int variant, PropSink& sink);

	// A city's skyline along the rim of the land.
	void BuildBackdrop(const Track& track, PropSink& sink, const glm::vec2& origin, const glm::vec2& size);

	// Prop pieces the builder reuses (tunnel lamps, barrier posts).
	void PropLamp(FlatMesh& mesh, const glm::vec3& base, float yaw, float height, int headSwatch);

} // namespace TakedownRush
