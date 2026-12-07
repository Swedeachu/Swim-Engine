#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <vector>

// Procedural textures in the style of PS2-era racers: small, tiling, hand-painted looking
// images (asphalt with painted lines, grass, sand, snow, rock strata, concrete, facades
// with lit windows) generated once per track. RGBA8, sRGB colour unless noted.
namespace Game::Racing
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

	// Detail images made by Tools/RacingTextures/make_racing_textures.py (asphalt, concrete,
	// grime, grit .tga in `folder`): tiling colour multipliers (128 = x1) the generators below
	// lay their tints, lines and layout over. Loaded once; missing files leave the procedural
	// grain in place. Returns how many images were found.
	int LoadTextureDetail(const std::filesystem::path& folder);

	// Reads an uncompressed 24/32-bit TGA (either origin) into RGBA8; false if it is not one.
	bool ReadTga(const std::filesystem::path& path, TextureImage& out);

	// Asphalt; the texture's u runs across the whole road (`widthMetres`), v along it (one
	// repeat of `lengthMetres`).
	TextureImage MakeRoadTexture(const std::vector<RoadLine>& lines, const glm::vec3& asphalt, float wear, std::uint32_t seed, float widthMetres = 20.0f,
		float lengthMetres = 24.0f);

	// The road's surface map (metal-rough: g roughness, b metal); wet roads are glossy.
	TextureImage MakeRoadSurface(float wetness, std::uint32_t seed);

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

	// 256 x 256, tiles seamlessly; `tint` multiplies the base look.
	TextureImage MakeGroundTexture(GroundKind kind, const glm::vec3& tint, std::uint32_t seed);

	// Concrete with stains and a painted top band (barriers, tunnels, overpasses).
	// With `tags`, graffiti on it.
	TextureImage MakeConcreteTexture(const glm::vec3& tint, const glm::vec3& band, std::uint32_t seed, bool tags = false);

	// Facade atlas: four 512 x 512 quadrants, each 4 windows by 4 floors: glass tower (0,
	// top left), brick (1, top right), stucco with shutters (2, bottom left), eastern
	// timber shophouse (3, bottom right). `stucco` tints quadrant 2.
	TextureImage MakeFacadeAtlas(const glm::vec3& stucco, std::uint32_t seed);

	// The atlas' night windows (emissive): a share of the windows lit warm.
	TextureImage MakeFacadeEmissive(float lit, std::uint32_t seed);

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
	};

	struct SwatchPaint
	{
		glm::vec3 Color{ 0.5f };
		float Roughness = 0.7f;
		float Metallic = 0.0f;
		glm::vec3 Emissive{ 0.0f };
		Grain Pattern = Grain::Plain;
	};

	struct PaletteImages
	{
		TextureImage Color;
		TextureImage Surface;
		TextureImage Emissive;
	};

	// `dirt` 0..1: dust, grime and wear over everything (the PS2-era look: nothing is clean).
	PaletteImages MakePaletteImages(int size, const std::vector<SwatchPaint>& swatches, float dirt, std::uint32_t seed);

	// Shared by the facade atlas and the builder: the uv rectangle of a quadrant.
	inline glm::vec2 FacadeOrigin(int style)
	{
		return glm::vec2(static_cast<float>(style % 2) * 0.5f, static_cast<float>(style / 2) * 0.5f);
	}

	// Metres one facade quadrant covers: 4 windows wide, 4 floors high.
	inline constexpr float FacadeTileWidth = 12.0f;
	inline constexpr float FacadeTileHeight = 14.0f;

} // namespace Game::Racing
