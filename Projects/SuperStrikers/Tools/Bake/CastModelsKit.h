#pragma once

#include "Tools/Bake/CastModels.h"
#include "Sim/Teams.h"

#include <utility>

// What the models have in common: the materials, a footballer's body to dress and hang a head on,
// eyes, mouths, gloves and boots.
namespace SuperStrikers::Art
{

	// Places in Sculpture::Matters.
	enum Stuff : MatterId
	{
		MShirt,
		MTrim,
		MAccent,
		MShorts,
		MSock,
		MBoot,
		MSole,
		MLace,
		MGlove,
		MSkin,
		MSkin2,
		MEye,
		MMouth,
		MTeeth,
		MHair,
		MHair2,
		MMetal,
		MDark,
		MGlow,
		MCloth,
		MLeather,
		MHorn,
		MExtra,
		MExtra2,
		MStuffCount
	};

	// Half widths and radii of a body, metres.
	struct Flesh
	{
		float ChestW = 0.2f;
		float ChestD = 0.13f;
		float WaistW = 0.15f;
		float WaistD = 0.11f;
		float HipW = 0.16f;
		float HipD = 0.12f;
		float Belly = 0.0f;	   // Out in front.
		float Neck = 0.06f;
		float Shoulder = 0.075f;
		float Arm = 0.052f;
		float Fore = 0.047f;
		float Wrist = 0.034f;
		float Thigh = 0.085f;
		float Knee = 0.058f;
		float Calf = 0.062f;
		float Shank = 0.042f;  // Over the ankle.
		float Hand = 0.045f;   // Half as wide as the palm.
		float Boot = 0.052f;
		float Sleeve = 0.55f;  // How far down the upper arm; 0 none, past 1 down the forearm.
		float Leg = 0.8f;	   // The shorts, down the thigh.
		float Sock = 0.8f;	   // Up the shin.
		float Loose = 1.0f;	   // Of the cloth.
		int Fingers = 4;
		bool Gloves = false;   // A keeper's.
		MatterId Arms = MSkin;
		MatterId Legs = MSkin;
		MatterId Hands = MSkin;
		float Cell = 0.024f;
		float FineCell = 0.013f; // Hands and boots.
		bool Shirt = true;
		bool Boots = true;
		float Muscle = 0.4f;
	};

	// A character begun: its skeleton, the usual materials in its colours.
	Character Begin(int team, Part part, bool away, const Build& build, std::vector<Chain> chains = {});

	// Trunk, arms and legs in a kit (a group), then hands and boots (another).
	void Dress(Character& c, const Flesh& flesh);

	// Kit pattern, number, crest, trims: the painter every figure starts from. `then`: more of its own.
	void PaintKit(Character& c, int team, Part part, bool away, const Flesh& flesh, Painter then = {});

	// Two eyeballs (their own group) at Build::Eye, and lids and brows of `skin` over them. `wide`:
	// stretches the balls. Brows of `brow` when thick > 0.
	struct EyeShape
	{
		float Radius = 0.036f;
		glm::vec3 Stretch{ 1.0f };
		float Turn = 0.0f;	 // Degrees outward.
		MatterId Lid = MSkin;
		MatterId Brow = MHair;
		float BrowThick = 0.012f;
		float BrowLong = 1.25f; // Over the eye's width.
		float BrowUp = 1.25f;
		float Slant = 8.0f;	 // Degrees the brows come down inward.
		bool Lids = true;
		float Cell = 0.0f;	 // 0: by the radius.
	};

	void Eyes(Character& c, const EyeShape& shape);

	// A mouth cut into the group being made: from corner to corner through `middle`; the corners up by
	// `smile` and back by `round`. Teeth go into their own group with TeethRow.
	void CutMouth(Character& c, const glm::vec3& middle, float half, float open, float smile, float round);

	void TeethRow(Character& c, const glm::vec3& middle, float half, float tall, float smile, float round, int count, bool lower, float sharp = 0.0f);

	// A bone's length of straps, seams and rivets.
	void Rivets(Character& c, const Brush& brush, const std::vector<glm::vec3>& at, float size);

	inline glm::vec3 Hex(std::uint32_t rgb)
	{
		return glm::vec3(static_cast<float>((rgb >> 16u) & 255u), static_cast<float>((rgb >> 8u) & 255u), static_cast<float>(rgb & 255u)) / 255.0f;
	}

	inline Matter Make(const glm::vec3& color, const glm::vec3& other, Grain kind, float rough, float metal = 0.0f, float size = 1.0f, float deep = 1.0f)
	{
		Matter m;
		m.Color = color;
		m.Other = other;
		m.Kind = kind;
		m.Rough = rough;
		m.Metal = metal;
		m.Size = size;
		m.Deep = deep;
		return m;
	}

	// Points of a chain from `from` along `step`, turned a little more each time (`bend` added to it).
	std::vector<glm::vec3> Along(const glm::vec3& from, const glm::vec3& step, const glm::vec3& bend, int joints);

	// The captains and the crews, one function each.
	Character MakeGantry(int team, bool away);
	Character MakeMarlow(int team, bool away);
	Character MakeVixa(int team, bool away);
	Character MakeMort(int team, bool away);
	Character MakeEmber(int team, bool away);
	Character MakeTamba(int team, bool away);
	Character MakeYrsa(int team, bool away);
	Character MakeOhma(int team, bool away);
	Character MakeZephra(int team, bool away);
	Character MakeBarnaby(int team, bool away);
	Character MakeMoss(int team, bool away);
	Character MakeNova(int team, bool away);

	Character MakeCrew(int team, bool keeper, bool away);

} // namespace SuperStrikers::Art
