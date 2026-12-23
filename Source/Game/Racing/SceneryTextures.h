#pragma once

#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>

// The roadside's cut-out textures: leaves, boughs and fronds for the trees (alpha-tested
// cards), and the billboards, banners and road signs.
namespace Game::Racing
{

	// Cells of the foliage atlas (FoliageColumns x FoliageRows). A card's v = 1 is where the
	// piece grows from, v = 0 its tip.
	enum FoliageCell : int
	{
		LeafClump = 0, // A broadleaf spray.
		LeafBough,	   // A conifer bough.
		LeafFrond,	   // A palm frond, stem to tip.
		LeafColumn,	   // Dense upright growth (cypress, hedges).
		LeafGrass,	   // A tuft of long grass.
		LeafBlossom,   // Cherry blossom.
		LeafShrub,	   // A low bush.
		LeafWeeds,	   // Dry stalks.
		LeafCellCount
	};

	inline constexpr int FoliageColumns = 4;
	inline constexpr int FoliageRows = 2;

	// People, cut out the same way in textures of their own: CrowdStrips groups of spectators, each
	// CrowdWidth x CrowdHeight metres from their seats up, cheering through CrowdFrames pictures.
	inline constexpr int CrowdFrames = 8;
	inline constexpr int CrowdStrips = 8;
	inline constexpr float CrowdWidth = 4.6f;
	inline constexpr float CrowdHeight = 2.3f;

	// RGBA (sRGB colour, alpha coverage), 2048 x 1024.
	TextureImage MakeFoliageAtlas(const TrackTheme& theme, std::uint32_t seed);

	// Cells of the sign atlas: 2 x 4 wide advertising hoardings (2:1), then a row of road signs.
	inline constexpr int SignAdCount = 8;
	inline constexpr int SignPanelCount = 4; // Direction signs (2:1), after the ads.

	inline constexpr int SignStripes = 12; // Yellow and black, leaning; flipped it leans the other way.
	inline constexpr int SignFork = 13;	   // Arrows to either side.
	inline constexpr int SignTarget = 14;  // The boards to smash through.
	inline constexpr int SignWorks = 15;   // Chevrons all one way.

	struct SignRect
	{
		glm::vec2 Min;
		glm::vec2 Max;
	};

	SignRect CrowdCell(int strip);

	SignRect SignCell(int cell);

	// The moving screens: ScreenFrames pictures, shown in turn, each with 2 x 2 screens (2:1).
	inline constexpr int ScreenCount = 4;
	inline constexpr int ScreenFrames = 16;

	SignRect ScreenCell(int cell);

	// 1024 x 512 sRGB: rows of coloured lamps, seen from across the street.
	TextureImage MakeScreenFrame(const TrackTheme& theme, int frame);

	// 1024 x 256 RGBA.
	TextureImage MakeCrowdFrame(const TrackTheme& theme, std::uint32_t seed, int frame);

	// The walls of light that close a road: ArrowsAcross chevrons of yellow bulbs side by side,
	// pointing along u, one after the other lit through ArrowFrames pictures. 1024 x 256 RGBA.
	inline constexpr int ArrowsAcross = 4;
	inline constexpr int ArrowFrames = 8;
	TextureImage MakeArrowFrame(int frame);

	// 2048 x 4096 sRGB colour. Every brand on it is made up.
	TextureImage MakeSignAtlas(const TrackTheme& theme, std::uint32_t seed);

} // namespace Game::Racing
