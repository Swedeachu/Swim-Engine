#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace Engine
{
	class ProjectFiles;
}

// Procedural textures in the style of PS2-era racers: small, tiling, hand-painted looking
// images (asphalt with painted lines, grass, sand, snow, rock strata, concrete, facades
// with lit windows) generated once per track. RGBA8, sRGB colour unless noted.
namespace Engine::Procedural
{

	struct TextureImage
	{
		int Width = 0;
		int Height = 0;
		std::vector<std::uint8_t> Pixels;

		TextureImage() = default;

		TextureImage(int w, int h) : Width(w), Height(h), Pixels(static_cast<std::size_t>(w * h * 4), 255) {}

		void Set(int x, int y, const glm::vec3& c, float a = 1.0f);
		glm::vec3 Get(int x, int y) const;
	};

	// A painted line across the road texture: centre (0..1 of the width), width (0..1),
	// colour, dashed or solid, and doubled (two thin lines).
	struct RoadLine
	{
		float Centre = 0.5f;
		float Width = 0.01f;
		glm::vec3 Color{ 0.9f };
		bool Dashed = false;
		bool Double = false;
	};

	enum class TunnelStyle
	{
		Tiled,
		Subway, // Glazed green under the harbour.
		Rock,
		Ice,
		Brick,
		Steel,
		Aquarium,
		Arcade, // Red timber and paper screens.
	};

	inline constexpr float TunnelHaunch = 0.4f; // v where the wall's arch meets the ceiling; 0 is the ceiling's middle, 1 the road.

	struct TunnelImages
	{
		TextureImage Color;
		TextureImage Glow; // The light of the lamps on it.
		float Roughness = 0.6f;
	};

	// The lining of a tunnel, 8 m along (u) and from the ceiling's middle down to the road (v).
	TunnelImages MakeTunnelTextures(TunnelStyle style, const glm::vec3& accent, const glm::vec3& rock, std::uint32_t seed);

	// Detail images made by tools/SurfaceTextures/make_surface_textures.py (asphalt, concrete,
	// grime, grit .tga in `folder` of a project, "Assets/Textures/Surfaces"): tiling colour multipliers (128 = x1) the generators below
	// lay their tints, lines and layout over. Loaded once; missing files leave the procedural
	// grain in place. Returns how many images were found.
	int LoadTextureDetail(const std::shared_ptr<const ProjectFiles>& files, std::string_view folder);

	// Reads an uncompressed 24/32-bit TGA (either origin) into RGBA8; false if it is not one.
	bool ReadTga(const std::filesystem::path& path, TextureImage& out);

	bool ReadTga(std::span<const std::byte> file, TextureImage& out);

	// Asphalt; the texture's u runs across the whole road (`widthMetres`), v along it (one
	// repeat of `lengthMetres`).
	TextureImage MakeRoadTexture(const std::vector<RoadLine>& lines, const glm::vec3& asphalt, float wear, std::uint32_t seed, float widthMetres = 20.0f,
		float lengthMetres = 24.0f);

	// The road's surface map (metal-rough: g roughness, b metal), half the size of `road`:
	// polished aggregate, smoother tar and paint; wet roads are glossy.
	TextureImage MakeRoadSurface(const TextureImage& road, float wetness, std::uint32_t seed);

	// A normal map read off a colour texture: light grain stands proud of dark cracks and joints.
	TextureImage MakeNormalFromColor(const TextureImage& color, float strength, bool tileV = true);

	// A surface map (metallic-roughness) read off a colour texture, so a material is not one
	// even sheen: grime and dark mortar go rough, clean patches get a little sheen, mottled by
	// noise; `glass` picks out dark, cool window panes and makes them mirror-smooth.
	TextureImage MakeSurfaceFromColor(const TextureImage& color, float roughness, float variation, bool glass, std::uint32_t seed);

	enum class GroundKind : std::uint8_t
	{
		Grass,
		DryGrass,
		Sand,
		Snow,
		Dirt,
		Rock,
		Pavement,
		Gravel,
		RedRock,
	};

	// 512 x 512, tiles seamlessly; `tint` multiplies the base look.
	TextureImage MakeGroundTexture(GroundKind kind, const glm::vec3& tint, std::uint32_t seed);

	// Boards across the way, nailed at both ends: tiles both ways.
	TextureImage MakePlankTexture(const glm::vec3& tint, std::uint32_t seed);

	// Weathered cast concrete (barriers, tunnels, overpasses): joints, rain runs, road grime and
	// tyre rubs. With `tags`, scrapes of paint in `band`'s colour.
	TextureImage MakeConcreteTexture(const glm::vec3& tint, const glm::vec3& band, std::uint32_t seed, bool tags = false);

	// The facade atlas: eight modules (FacadeColumns x FacadeRows), each 8 windows by 8 floors:
	// 0 curtain-wall glass, 1 brick, 2 plaster with shutters (`stucco` tints it), 3 eastern timber,
	// 4 raw concrete office, 5 dressed stone, 6 apartments with balconies, 7 shop fronts (each
	// floor a row of them). `lit`: the share of windows glowing at night (0 by day).
	struct FacadeImages
	{
		TextureImage Color;	   // sRGB.
		TextureImage Normal;
		TextureImage Surface;  // Metal-rough.
		TextureImage Emissive; // sRGB, half size.
	};

	FacadeImages MakeFacades(const glm::vec3& stucco, float lit, std::uint32_t seed, int module = 1024);

	inline constexpr int FacadeColumns = 4;
	inline constexpr int FacadeRows = 2;
	inline constexpr int FacadeShops = 7;

	// Palette atlases: 16 x 16 swatches, each a small grimy texture of a kind of surface.
	enum class Grain : std::uint8_t
	{
		Plain,
		Paint,
		Glass,
		Chrome,
		Plastic,
		Rubber,
		Rust,
		Burnt, // Steel a fire has been over; its emissive shows only in the cracks.
		Concrete,
		Wood,
		Bark,
		Leaves,
		Metal,
		Rock,
		Snow,
		Sand,
		Thatch,
		Emissive,
		Tiles, // Roof tiles.
		Lacquer, // One clean colour: fresh paint. Its flakes and depth come from the shader.
	};

	struct SwatchPaint
	{
		glm::vec3 Color{ 0.5f };
		float Roughness = 0.7f;
		float Metallic = 0.0f;
		glm::vec3 Emissive{ 0.0f };
		Grain Pattern = Grain::Plain;
		float Coat = 0.0f; // Car paint (MaterialDesc::CarPaint): 1 all of it, 0.5 flakes without the turning colour.
	};

	struct PaletteImages
	{
		TextureImage Color;
		TextureImage Surface;
		TextureImage Emissive;
	};

	// `dirt` 0..1: dust, grime and wear over everything (the PS2-era look: nothing is clean).
	PaletteImages MakePaletteImages(int size, const std::vector<SwatchPaint>& swatches, float dirt, std::uint32_t seed);

	// The swatches a palette is painted from, as a file: what a FlatMesh from a file needs to be seen.
	bool SaveSwatches(const std::filesystem::path& path, const std::vector<SwatchPaint>& swatches);

	std::vector<SwatchPaint> LoadSwatches(const std::filesystem::path& path); // Empty: not there.
	std::vector<SwatchPaint> ReadSwatches(std::istream& file);

	// The uv corner (top left) and size of a facade module in the atlas.
	inline glm::vec2 FacadeOrigin(int style)
	{
		return glm::vec2(static_cast<float>(style % FacadeColumns) / FacadeColumns, static_cast<float>(style / FacadeColumns) / FacadeRows);
	}

	inline glm::vec2 FacadeSpan()
	{
		return glm::vec2(1.0f / FacadeColumns, 1.0f / FacadeRows);
	}

	// Metres one module covers: 8 windows wide, 8 floors high.
	inline constexpr float FacadeTileWidth = 24.0f;
	inline constexpr float FacadeTileHeight = 28.0f;
	inline constexpr float FacadeWindow = 3.0f;
	inline constexpr float FacadeFloor = 3.5f;

} // namespace Engine::Procedural
