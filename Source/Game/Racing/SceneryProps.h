#pragma once

#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/Track.h"
#include "Game/Racing/UvMesh.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <random>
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
		// Emissive from here on.
		EnvLampHead,
		EnvSodium,
		EnvLantern,
		EnvNeonPink,
		EnvNeonCyan,
		EnvNeonYellow,
		EnvFlame,
		EnvWindowWarm,
		EnvSignLight,
		EnvBeacon,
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

	// Where geometry goes while the props are scattered: by chunk, so each chunk is one mesh.
	struct PropSink
	{
		// Palette geometry (most props) and facade-textured geometry (building walls), and
		// rock-textured geometry (mesas, cliffs) for the given world point.
		std::function<FlatMesh&(const glm::vec3&)> Flat;
		std::function<UvMesh&(const glm::vec3&)> Facade;
		std::function<UvMesh&(const glm::vec3&)> Rock;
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

	// Scatters the theme's props along every path, the start gantry and corner chevrons.
	PropCounts ScatterProps(const Track& track, PropSink& sink, std::uint32_t seed);

	// A distant ring of hills, peaks or a skyline beyond the terrain, for the horizon.
	void BuildBackdrop(const Track& track, PropSink& sink, const glm::vec2& centre, float radius);

	// Prop pieces the builder reuses (tunnel lamps, barrier posts).
	void PropLamp(FlatMesh& mesh, const glm::vec3& base, float yaw, float height, int headSwatch);

} // namespace Game::Racing
