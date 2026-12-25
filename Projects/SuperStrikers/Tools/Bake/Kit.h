#pragma once

#include "Art/Crowd.h"
#include "Art/GroundParts.h"
#include "Art/StadiumShape.h"
#include "Engine/Runtime/Procedural/FlatMesh.h"
#include "Engine/Runtime/Procedural/PreparedContent.h"
#include "Engine/Runtime/Procedural/SurfaceTextures.h"
#include "Engine/Runtime/Procedural/UvMesh.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// What the five grounds are made with: paint, lettering, pipes, trusses, and the list of parts
// each of them fills in (Crusher.cpp and its neighbours).
namespace SuperStrikers::Grounds
{

	using Engine::Procedural::FlatMesh;
	using Engine::Procedural::MaterialSpec;
	using Engine::Procedural::PreparedMaterial;
	using Engine::Procedural::TextureImage;
	using Engine::Procedural::UvMesh;

	float TileFbm(float u, float v, int period, int octaves, std::uint32_t seed); // Repeats every 1 in u and v.

	// --- Swatches ---------------------------------------------------------------------------

	enum Prop : int
	{
		Steel,
		SteelDark,
		SteelBright,
		Rust,
		RustDark,
		Concrete,
		ConcreteDark,
		Yellow,
		Red,
		Blue,
		Teal,
		Green,
		Orange,
		White,
		Cream,
		Black,
		Rubber,
		Wood,
		WoodDark,
		Glass,
		Chrome,
		Canvas,
		Tarp,
		GoalWhite,
		Plastic,
		PlasticDark,
		Beige,
		Slag,
		Brick,
		Skin,
		Cloth,
		HomeMain,
		HomeSecond,
		HomeAccent,
		AwayMain,
		AwaySecond,
		AwayAccent,
		PropCount,
		// Lit from within; a material of their own (Glows).
		GlowWhite = 0,
		GlowWarm,
		GlowSodium,
		GlowRed,
		GlowGreen,
		GlowBlue,
		GlowCyan,
		GlowPink,
		GlowYellow,
		GlowViolet,
		GlowEmber,
		GlowMolten,
		GlowWindow,
		GlowHome,
		GlowAway,
		GlowCount,
	};

	PreparedMaterial MakeProps(const std::string& name, float dirt);
	PreparedMaterial MakeGlows(const std::string& name);

	// What the people of a club wear.
	Engine::Procedural::PaletteImages PaintFans(const Colours& colors);

	FlatMesh BuildFans(int cast, int half, FanPose pose, int detail);

	glm::vec3 Srgb(const glm::vec3& linear);

	// --- Paint ------------------------------------------------------------------------------

	// Fonts for a system without those it wants. The detail images are the project's.
	void SetFontFolder(const std::filesystem::path& fonts);

	enum class Type
	{
		Poster,	 // Impact, or the heaviest there is.
		Stencil,
		Wide,	 // Arial Black.
		Hand,
	};

	// Coverage 0..1 of a line of lettering, `height` pixels from baseline to the top of a capital.
	struct Mask
	{
		int Width = 0;
		int Height = 0;
		int Baseline = 0;
		std::vector<float> Cover;

		float At(int x, int y) const
		{
			return x < 0 || y < 0 || x >= Width || y >= Height ? 0.0f : Cover[static_cast<std::size_t>(y) * static_cast<std::size_t>(Width) + static_cast<std::size_t>(x)];
		}
	};

	// `wobble`: every letter leans and hops its own way, up to so much (0..1): spray paint.
	Mask Letter(std::string_view text, float height, Type type, float lean = 0.0f, float stretch = 1.0f, float wobble = 0.0f, std::uint32_t seed = 1, int pad = 0);

	// Distance in pixels from everything covered.
	std::vector<float> Spread(const Mask& mask);

	// An sRGB picture being painted, in pixels. Alpha is coverage (cut-outs), or 1.
	class Picture
	{

	  public:

		Picture(int width, int height, const glm::vec3& color, float alpha = 1.0f);

		int Width() const { return width; }

		int Height() const { return height; }

		// Painting stays inside this rectangle (an atlas cell).
		void Clip(int x, int y, int w, int h);

		void Blend(int x, int y, const glm::vec3& color, float amount);

		void Rect(float x, float y, float w, float h, const glm::vec3& color, float amount = 1.0f, float soft = 0.7f);

		void Disc(const glm::vec2& centre, float radius, const glm::vec3& color, float amount = 1.0f, float soft = 0.7f);

		void Ring(const glm::vec2& centre, float radius, float width, const glm::vec3& color, float amount = 1.0f);

		void Line(const glm::vec2& a, const glm::vec2& b, float width, const glm::vec3& color, float amount = 1.0f);

		void Polygon(const std::vector<glm::vec2>& points, const glm::vec3& color, float amount = 1.0f);

		// Leaning stripes over a rectangle.
		void Stripes(float x, float y, float w, float h, float pitch, float lean, const glm::vec3& a, const glm::vec3& b);

		// `at` is the middle; the text is fitted into maxWidth.
		void Text(std::string_view text, const glm::vec2& at, float height, float maxWidth, Type type, const glm::vec3& color, float lean = 0.0f, const glm::vec3* outline = nullptr, float outlineWidth = 0.0f);

		// A piece in spray paint: fat outline, a second one round it, a fade inside, a shine and drips.
		void Graffiti(std::string_view text, const glm::vec2& at, float height, float maxWidth, const glm::vec3& top, const glm::vec3& bottom, const glm::vec3& outline, const glm::vec3& halo, std::uint32_t seed);

		// Over every pixel in the clip: shade(x, y, colour, alpha).
		void Each(const std::function<void(int, int, glm::vec3&, float&)>& shade);

		// Scuffs, runs of dirt, chips down to `under`: nothing here is new.
		void Weather(float amount, const glm::vec3& under, std::uint32_t seed);

		TextureImage ToImage() const;

		glm::vec3 Get(int x, int y) const { return pixels[Index(x, y)]; }

	  private:

		std::size_t Index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); }

		int width;
		int height;
		glm::ivec4 clip{ 0 };
		std::vector<glm::vec3> pixels;
		std::vector<float> alphas;
	};

	// --- Shapes -----------------------------------------------------------------------------

	glm::mat3 Yaw(float radians);

	// A round bar from a to b.
	void Tube(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float radius, int segments, int swatch, bool caps = true);

	// A square bar.
	void Bar(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float half, int swatch);

	// An I-beam.
	void Beam(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float width, float height, int swatch, const glm::vec3& up = glm::vec3(0, 1, 0));

	// A lattice mast or jib: four chords, laced.
	void Truss(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float half, float bay, float chord, int swatch, const glm::vec3& up = glm::vec3(0, 1, 0));

	void Rail(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float height, float spacing, int swatch);

	void Chain(FlatMesh& mesh, const glm::vec3& top, float length, float link, int swatch);

	void Rope(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float sag, float radius, int swatch, int pieces = 10);

	void Drum(FlatMesh& mesh, const glm::vec3& base, int swatch, float yaw = 0.0f);

	// A flat rectangle of a tiling texture, `tile` metres to a repeat, seen from `up`.
	void Sheet(UvMesh& mesh, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& down, float halfRight, float halfDown, float tile);

	// A picture (uv from min to max) on a rectangle, reading along `right`.
	void Panel(UvMesh& mesh, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& up, float halfRight, float halfUp, const glm::vec2& uvMin = glm::vec2(0.0f), const glm::vec2& uvMax = glm::vec2(1.0f));

	// Level floor from x0..x1, z0..z1, cut into pieces no larger than `most` so that it is lit and culled well.
	void Floor(UvMesh& mesh, float x0, float x1, float z0, float z1, float y, float tile, float most = 12.0f);

	// The lamp bank of a flood: a frame, its lamps (material Flood) facing the target.
	void FloodBank(FlatMesh& frame, UvMesh& lamps, const Flood& flood);

	// --- The list of parts ------------------------------------------------------------------

	struct ScreenSpot
	{
		glm::vec3 Centre{ 0.0f };
		glm::vec3 Right{ 1.0f, 0.0f, 0.0f }; // As its viewers read it.
		glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
		float HalfWidth = 1.0f;
		float HalfHeight = 0.6f;
		int View = 0;
		bool Tube = false; // Curved glass.
		float Glow = 1.0f;
	};

	struct Lamp
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Color{ 1.0f };
		float Intensity = 30.0f;
		float Range = 14.0f;
		glm::vec3 Direction{ 0.0f }; // Not zero: a spot.
		float Cone = 0.5f;
		float Flicker = 0.0f; // 0..1.
		bool Shadows = false;
		bool Screen = false; // The glow of a screen: it goes with the picture.
		bool NightOnly = false;
		int Club = -1; // Of its colour: 0 home, 1 away.
		bool Caged = false; // Hangs on the fences.
	};

	enum class Fume : std::uint8_t
	{
		Sparks,	  // A burst of grinding or welding, falling.
		Shower,	  // A steady fountain.
		Smoke,
		Steam,
		Flames,
		Embers,
		Flare,	  // Coloured smoke in the crowd: only while a side celebrates.
		Confetti, // Likewise.
	};

	struct Fuming
	{
		Fume Kind = Fume::Sparks;
		glm::vec3 At{ 0.0f };
		glm::vec3 Direction{ 0.0f, 1.0f, 0.0f };
		float Scale = 1.0f;
		glm::vec3 Color{ 1.0f };
		float Every = 0.0f; // Seconds between bursts; 0: all the time.
		int Side = -1;		// Flare and Confetti.
	};

	struct Mover
	{
		std::string Name;
		std::string Material;
		FlatMesh Flat; // Either this
		UvMesh Uv;	   // or that.
		std::string Mesh; // Or one that others use too.
		GroundMover Moves;
		GroundPose Rest;
		bool Shadows = true;
		std::vector<Lamp> Lamps; // In its own space.
	};

	struct Instance
	{
		std::string Mesh;
		std::string Material;
		glm::mat4 Where{ 1.0f };
		bool Shadows = true;
	};

	struct SharedMesh
	{
		FlatMesh Flat;
		UvMesh Uv;
		float Tile = 1.2f;
	};

	// Everything a ground is made of. A mesh's key is its material, and after a colon which lump of
	// it: "Props:far". The lumps are culled one by one.
	struct Ground
	{
		int Stadium = 0;
		Pitch P;
		std::uint32_t Seed = 1;

		std::map<std::string, FlatMesh> Flats;
		std::map<std::string, UvMesh> Uvs;
		std::map<std::string, SharedMesh> Shared;
		std::vector<std::pair<std::string, std::function<PreparedMaterial(const std::string& name)>>> Materials; // By key.
		std::vector<Instance> Instances;
		std::vector<Mover> Movers;
		std::vector<ScreenSpot> Screens;
		std::vector<Lamp> Lamps;
		std::vector<Fuming> Fumes;
		std::vector<FanRow> Fans;
		std::vector<glm::vec4> Flags; // Feet and yaw of who waves one.
		std::vector<std::string> NoShadow; // Keys.
		std::vector<std::string> Snowy;	   // Keys whose level tops the snow lies on.

		FlatMesh& Flat(const std::string& key) { return Flats[key]; }

		UvMesh& Uv(const std::string& key) { return Uvs[key]; }

		void Material(const std::string& key, std::function<PreparedMaterial(const std::string& name)> make) { Materials.emplace_back(key, std::move(make)); }

		// The edges of the painted floor.
		float X() const { return P.HalfLength + Margin; }

		float Z() const { return P.HalfWidth + Margin; }

		float Random(float low, float high)
		{
			Seed = Seed * 1664525u + 1013904223u;
			return low + (high - low) * static_cast<float>((Seed >> 8u) & 0xffffu) / 65535.0f;
		}

		int Pick(int count) { return std::min(static_cast<int>(Random(0.0f, static_cast<float>(count))), count - 1); }

		// A row of people from a to b, looking `facing`.
		void Row(const glm::vec3& a, const glm::vec3& b, const glm::vec2& facing, float fill, int side = -1) { Fans.push_back({ a, b, facing, fill, side }); }
	};

	// Terraces that rise slowly on the broadcast camera's side, under its line of sight, with people
	// on them: from `from` metres behind the painted floor. Steps are of material `key`.
	void NearTerrace(Ground& ground, const std::string& key, float from, float halfLength, int rows, float tile, float fill);

	// The ground round the painted floor, at the same height, out to the given edges.
	void Surround(Ground& ground, const std::string& key, float x0, float x1, float z0, float z1, float tile);

	// Steps with people on them along one side: from `a` to `b` (the foot of the first row), rising
	// away from `facing`. Of material `key`; -1 of rows' rail: none.
	void Steps(Ground& ground, const std::string& key, const glm::vec3& a, const glm::vec3& b, const glm::vec2& facing, int rows, float depth, float rise, float tile, float fill);

	// A house front of the facade atlas on every side of a box: `foot` the middle of its base.
	void Tower(Ground& ground, const std::string& key, const glm::vec3& foot, const glm::vec2& half, float height, int style, float yaw = 0.0f);

	// The atlas those are cut from.
	void AddFacades(Ground& ground, const glm::vec3& stucco, float lit, float glow);

	void BuildCrusher(Ground& ground);
	void BuildDocks(Ground& ground);
	void BuildRooftop(Ground& ground);
	void BuildFoundry(Ground& ground);
	void BuildColosseum(Ground& ground);

	Ground BuildGround(int stadium, const Pitch& pitch);

	// The glass of all its screens by view, and the grids over them.
	void BuildScreens(Ground& ground);
	PreparedMaterial PaintGrid(const std::string& name, bool tube);
	PreparedMaterial PaintTestCard(const std::string& name, int stadium);

	UvMesh SnowTops(const Ground& ground);
	PreparedMaterial PaintSnow(const std::string& name);

	// A tiling material straight from a colour picture: relief and sheen read off it.
	PreparedMaterial FromPicture(const std::string& name, const TextureImage& color, float relief, float roughness, float variation, const glm::vec3& tint = glm::vec3(1.0f));

	inline std::string MaterialOf(const std::string& key) { return key.substr(0, key.find(':')); }

} // namespace SuperStrikers::Grounds
