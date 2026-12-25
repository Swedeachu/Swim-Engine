#pragma once

#include "Art/CastBody.h"
#include "Art/GoalNets.h"
#include "Art/GroundParts.h"
#include "Art/StadiumShape.h"
#include "GroundScene.h"

#include "Engine/Runtime/Procedural/FlatMesh.h"
#include "Engine/Runtime/Procedural/PreparedContent.h"
#include "Engine/Runtime/Procedural/UvMesh.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Tools/AssetBaker/AssetBaker.h"

#include <functional>
#include <string>
#include <vector>

// SuperStrikersBaker makes the assets of Super Strikers that code works out. None of this is in
// the game, which loads the files (docs/Baking.md of the engine).
namespace SuperStrikers::Bake
{

	using MeshData = Engine::ProceduralMeshes::MeshData;

	// Of a .jpg: pictures here are full of grain and seen from some way off. Relief keeps more (95).
	inline constexpr int PhotoQuality = 84;

	void AddGrounds(Swim::AssetBaker::Baker& baker);  // What stands round the pitches, as models and prefabs.
	void AddPitches(Swim::AssetBaker::Baker& baker);  // The floors, and the kits of boards, fences and goals.
	void AddClubs(Swim::AssetBaker::Baker& baker);	  // What the clubs have painted and sewn.
	void AddCrowd(Swim::AssetBaker::Baker& baker);
	void AddCast(Swim::AssetBaker::Baker& baker);	  // Everybody who plays, the ball, and the ice somebody is frozen into.

	void AddMoves(Swim::AssetBaker::Baker& baker);	 // The animations of the cast.
	void AddNets(Swim::AssetBaker::Baker& baker);		 // The strings in the goals.
	void AddPitchThings(Swim::AssetBaker::Baker& baker); // Kegs, cans, puddles, ice, the wrecking ball, rings, lightning.
	void AddShowcase(Swim::AssetBaker::Baker& baker);  // The street behind the menus.
	void AddInterface(Swim::AssetBaker::Baker& baker); // The paper, paint and icons of the screens.

	// The same corner only once: what the shapes give are loose triangles.
	MeshData Weld(MeshData mesh);

	// A mesh of a ground's palette. The colours of the two clubs are parts with a material each, which
	// a match paints.
	std::uint32_t AddFlat(Swim::AssetBaker::ModelBuilder& model, const std::string& name, int stadium, const std::string& material, const Engine::Procedural::FlatMesh& mesh, float tile = 1.2f);

	Swim::Tooling::Image ToPicture(const Engine::Procedural::TextureImage& image);

	// Everybody who may be at home, or the visitors, each in every colours they may turn up in.
	void EachClub(bool home, const std::function<void(int team, bool swapped)>& take);

	Grounds::Colours ColoursIn(int team, bool swapped);

	// A club's letters on the floor of a pitch.
	void AddClubWord(Swim::AssetBaker::Baker& baker, int club);
	void AddClubBoards(Swim::AssetBaker::Baker& baker);
	void AddClubBanners(Swim::AssetBaker::Baker& baker);

	std::string Dump(const Art::BodyAsset& body);
	std::string Dump(const NetAsset& net);

	void AddMaterial(Swim::AssetBaker::Baker& baker, const std::string& path, const Engine::MaterialAsset& material);

	// Which pictures a painted material has.
	struct Pictures
	{
		bool Color = true;
		bool Surface = true;
		bool Normal = true;
		bool Glow = false;
		bool Alpha = false; // In the colour, which is then a .png.
	};

	// A painted material as files: "Materials/<name>.swimmat" and "Textures/<name> Color.jpg", " Surface",
	// " Normal", " Glow". `make` runs once for all of them, and not before one is asked for.
	// `others`: materials that start out the same, for a match to change.
	void AddPainted(Swim::AssetBaker::Baker& baker, const std::string& name, const Pictures& pictures, std::function<Engine::Procedural::PreparedMaterial()> make, const std::vector<std::string>& others = {});

} // namespace SuperStrikers::Bake
