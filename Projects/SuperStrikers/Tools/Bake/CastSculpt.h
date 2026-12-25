#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Art/CastRig.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <vector>

// Modelling the cast: solids put on the joints of a skeleton, melted into each other, carved,
// embossed and painted, then skinned with an even mesh whose weights follow from which solid is
// near, and baked: every texel of the character's own texture asks the solids themselves for their
// slope, their paint, their dirt and their shade, so the detail is far finer than the mesh.
namespace SuperStrikers::Art
{

	// How a material's surface is made up.
	enum class Grain : std::uint8_t
	{
		Smooth,
		Knit,	 // Sports jersey: a fine mesh.
		Rib,	 // Ribbed knit: cuffs, socks, collars.
		Leather,
		Skin,	 // Pores and blotches.
		Fur,	 // Strands along the limb.
		Scale,
		Feather,
		Brushed, // Metal with scratches and worn edges.
		Rust,
		Rock,
		Bone,
		Slime,
		Wood,
		Moss,
		Wool,
		Canvas,
		Eye,
	};

	// Colours are sRGB, 0..1.
	struct Matter
	{
		glm::vec3 Color{ 0.8f };
		glm::vec3 Other{ 0.8f }; // What the grain mixes in: strand tips, rust, blotches; a sclera.
		float Rough = 0.7f;
		float Metal = 0.0f;
		float Glow = 0.0f;	 // Of its own colour.
		Grain Kind = Grain::Smooth;
		float Size = 1.0f;	 // Of the grain.
		float Deep = 1.0f;	 // How much it stands out.
		float Grime = 0.5f;	 // How much dirt gathers in its folds.
		float Wear = 0.0f;	 // How bare its edges are.
	};

	struct EyeLook
	{
		glm::vec3 Iris{ 0.2f, 0.5f, 0.8f };
		glm::vec3 White{ 0.94f, 0.93f, 0.88f };
		float IrisSize = 0.62f;	 // Radians from the middle.
		float PupilSize = 0.32f;
		int Shape = 0; // 0 round, 1 an upright slit, 2 a bar lying down, 3 none (blank, glowing).
		float Glow = 0.0f;
	};

	// How a solid's surface is roughened.
	enum class Relief : std::uint8_t
	{
		None,
		Folds,	// Cloth gathered: ridges running round.
		Drape,	// Cloth hanging: ridges running down.
		Tufts,	// Clumped fur.
		Lumps,	// Rock, mud, coal.
		Dents,	// Beaten plate.
	};

	// A material's index into Sculpture::Matters.
	using MatterId = std::uint8_t;

	// How the next solid is put on.
	struct Brush
	{
		Joint On = Pelvis;		// Its coordinates start here, limbs hanging, and it moves with this.
		MatterId Of = 0;
		float Soft = 0.02f;		// Melts into what is there over this.
		bool Both = false;		// On the left as well (put it on the right).
		int Extra = -1;			// Moves with this loose joint instead.
		Relief Rough = Relief::None;
		float Amount = 0.0f;	// Metres of it.
		float Often = 1.0f;		// Lumps a metre or so, times ten.
		float Hug = 1.0f;		// How strongly it takes the skin near it along.
	};

	// A point of a tube or a hull.
	struct Stop
	{
		glm::vec3 At{ 0.0f };
		float R = 0.05f;	 // Half width (x) and, unless given, half depth.
		float Deep = -1.0f;
		int On = -1;		 // A joint (core or loose) of its own; At is still from Brush::On.
	};

	struct Solid
	{
		enum class Kind : std::uint8_t
		{
			Ball,
			Rod,
			Slab,
			Disc,
			Ring,
			Tube,
			Hull,
			Blade,
		};

		enum class Op : std::uint8_t
		{
			Add,
			Cut,   // Taken out; the hole is of its material.
			Raise, // What is there comes out by Amount within it.
			Paint, // Only its colour, within it.
		};

		Kind What = Kind::Ball;
		Op How = Op::Add;
		MatterId Of = 0;
		Relief Rough = Relief::None;
		bool Flip = false; // The mirrored one.
		float Soft = 0.02f;
		float Amount = 0.0f;
		float Often = 1.0f;
		float Hug = 1.0f;
		glm::mat3 Back{ 1.0f }; // Sculpted space to its own.
		glm::vec3 At{ 0.0f };
		glm::vec3 A{ 0.0f };
		glm::vec3 B{ 0.0f };
		float Ra = 0.05f;
		float Rb = 0.05f;
		std::vector<Stop> Stops;
		std::vector<float> Along; // Share of a tube's length at each stop.
		std::uint8_t Bone = Pelvis;
		glm::vec3 Min{ 0.0f }; // Sculpted space, relief included.
		glm::vec3 Max{ 0.0f };
	};

	// Solids that melt into each other. Each group is a mesh of its own cell size.
	struct Group
	{
		float Cell = 0.024f;
		float Texels = 1.0f; // Its share of the texture, over what its area asks for.
		float Bleed = 0.016f; // Over how far skin is shared between bones.
		bool Over = false;	 // Worn: what is just under it is tucked in, so nothing pokes through.
		std::vector<Solid> Solids;
	};

	// What a texel is made of, before light and dirt.
	struct Surface
	{
		glm::vec3 Color{ 0.8f };
		float Rough = 0.7f;
		float Metal = 0.0f;
		glm::vec3 Glow{ 0.0f }; // sRGB; times the material's emissive factor.
		float High = 0.0f;		// Metres out.
		float Grime = 0.5f;
		float Wear = 0.0f;
	};

	// Where a texel is.
	struct Spot
	{
		glm::vec3 At{ 0.0f };	  // Sculpted space.
		glm::vec3 Normal{ 0.0f };
		glm::vec3 On{ 0.0f };	  // From its solid's joint, limbs hanging (the right side for both).
		glm::vec3 Own{ 0.0f };	  // The solid's own coordinates.
		int Joint = 0;
		int Group = 0;
		bool Left = false;		  // On a mirrored solid.
		MatterId Of = 0;
	};

	// The last word on a texel: kit patterns, numbers, stripes, cracks. `shirt`: the number worn (0 none).
	using Painter = std::function<void(const Spot& spot, Surface& surface, int shirt)>;

	class Sculpture
	{

	  public:

		explicit Sculpture(Skeleton skeleton) : Bones(std::move(skeleton)) {}

		Skeleton Bones;
		std::vector<Matter> Matters;
		EyeLook Eyes;
		std::vector<Group> Groups;
		Painter Paint;
		bool Glows = false; // Has anything that shines: gets an emissive texture.

		// The solids that follow go into a new group.
		void Begin(float cell, float texels = 1.0f, float bleed = 0.016f);

		// Each gives back its solids to be changed (two when Both).
		Solid& Ball(const Brush& brush, const glm::vec3& at, const glm::vec3& radii, const glm::mat3& turn = glm::mat3(1.0f));
		Solid& Rod(const Brush& brush, const glm::vec3& a, const glm::vec3& b, float ra, float rb);
		Solid& Slab(const Brush& brush, const glm::vec3& at, const glm::vec3& half, float round, const glm::mat3& turn = glm::mat3(1.0f));
		// Flat round things: `half` thick each way along its Y.
		Solid& Disc(const Brush& brush, const glm::vec3& at, float radius, float half, float round, const glm::mat3& turn = glm::mat3(1.0f));
		// Round its Y.
		Solid& Ring(const Brush& brush, const glm::vec3& at, float radius, float thick, const glm::mat3& turn = glm::mat3(1.0f), float flat = 1.0f);
		// A round, bent tube through the stops: horns, tails, fingers, coils.
		Solid& Tube(const Brush& brush, std::vector<Stop> stops);
		// Oval sections one over the other (rising or falling Y of the joint): trunks, sleeves, hats.
		// `square`: 2 an ellipse, more a fuller section.
		Solid& Hull(const Brush& brush, std::vector<Stop> stops, float square = 2.2f, bool open = false);
		// A flat leaf from `root` to `tip`, `wide` across (along `across`): ears, fins, feathers, blades.
		Solid& Blade(const Brush& brush, const glm::vec3& root, const glm::vec3& tip, const glm::vec3& across, float wideRoot, float wideTip, float thick, float curl = 0.0f);

		// Turns the solid made last (both of it) into something else.
		void Cut();
		void Raise(float metres, float soft = 0.006f);
		void Tint(float soft = 0.004f);

		// How far it is to the group's surface at `p` (sculpted space).
		float Distance(int group, const glm::vec3& p) const;

	  private:

		Solid& Put(const Brush& brush, Solid solid);

		int last = 1; // Solids the last call made.

	};

	glm::mat3 Tilt(float x, float y = 0.0f, float z = 0.0f); // Degrees: about X, then Y, then Z.

	// --- Meshing and baking -----------------------------------------------------------------------

	struct Picture
	{
		int Size = 0;
		std::vector<std::uint8_t> Rgba;
	};

	// The mesh of a character and where each corner is in its texture.
	struct Skinned
	{
		Engine::ProceduralMeshes::SkinnedMeshData Data;
		std::vector<std::uint8_t> Group; // Of each corner.
		int Size = 1024;				 // Texels.
		int Triangles = 0;
	};

	// Fine first, then thinned to about `triangles` where that is seen least.
	Skinned MakeSkin(const Sculpture& sculpture, int texels, int triangles);

	struct Baked
	{
		std::vector<Picture> Color; // One for each shirt asked for.
		Picture Surface; // r shade, g roughness, b metal.
		Picture Normal;
		Picture Glow;	 // Only if anything does.
	};

	// Runs task(0 .. count - 1), on several threads if it likes.
	using Share = std::function<void(int count, const std::function<void(int)>& task)>;

	// `shirts`: the numbers to paint, one picture each (0: none).
	Baked Bake(const Sculpture& sculpture, const Skinned& skin, const std::vector<int>& shirts, const Share& share = {});

	// The colours alone again, with another painter (an away kit): the rest is the same.
	std::vector<Picture> BakeColors(const Sculpture& sculpture, const Skinned& skin, const std::vector<int>& shirts, const Share& share = {});

	// Which triangles look different with a number on.
	std::vector<bool> FindNumbers(const Sculpture& sculpture, const Skinned& skin, const std::vector<int>& shirts);

	// Noise the painters share: 0..1, and in octaves.
	float Noise(const glm::vec3& p);
	float Cloud(const glm::vec3& p, int octaves = 3);

	// Distance (in the glyph's own height) to a letter or digit drawn in strokes, its middle at the origin.
	float Glyph(char c, const glm::vec2& p);

	// The same for a word; `pitch`: from letter to letter.
	float Word(const char* text, const glm::vec2& p, float pitch = 0.78f);

} // namespace SuperStrikers::Art
