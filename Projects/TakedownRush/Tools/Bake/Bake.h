#pragma once

#include "Engine/Runtime/Procedural/FlatMesh.h"
#include "Engine/Runtime/Procedural/SurfaceTextures.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Tools/AssetBaker/AssetBaker.h"

#include <functional>
#include <string>

// What this game's own code makes, as files in Assets: TakedownRushBaker runs all of it, Build > Make
// Assets in the editor runs that. Nothing of it is in the game itself. What works out the shapes and
// pictures is in Generators; the files next to this one say what becomes which asset.
namespace TakedownRush::Bake
{

	void AddSounds(Swim::AssetBaker::Baker& baker);

	void AddCars(Swim::AssetBaker::Baker& baker);

	void AddHud(Swim::AssetBaker::Baker& baker);

	void AddPodium(Swim::AssetBaker::Baker& baker);

	void AddGarage(Swim::AssetBaker::Baker& baker);

	// Boost flames, and the driver.
	void AddEffects(Swim::AssetBaker::Baker& baker);

	// Every course's place (Places.cpp) and what stands in it.
	void AddPlaces(Swim::AssetBaker::Baker& baker);

	// The street and the roadsides of the loading screen.
	void AddReel(Swim::AssetBaker::Baker& baker);

	void AddMaterial(Swim::AssetBaker::Baker& baker, const std::string& path, const Engine::MaterialAsset& material);

	// One colour, no pictures. Linear.
	Engine::MaterialAsset Plain(const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive = glm::vec3(0.0f));

	Swim::Tooling::Image ToImage(const Engine::Procedural::TextureImage& image);

	// A mesh with every corner that triangles share kept once.
	Engine::ProceduralMeshes::MeshData Weld(const Engine::ProceduralMeshes::MeshData& mesh);

	// Painted for a material.
	struct SurfaceImages
	{
		Engine::Procedural::TextureImage Color;
		Engine::Procedural::TextureImage Normal;  // Empty: none,
		Engine::Procedural::TextureImage Surface; // here too,
		Engine::Procedural::TextureImage Glow;	  // and here.
	};

	enum SurfaceParts : unsigned
	{
		HasNormal = 1,
		HasSurface = 2,
		HasGlow = 4,
	};

	// A material that shows such pictures, Textures/<name> Color.jpg and so on.
	Engine::MaterialAsset WithPictures(Engine::MaterialAsset material, const std::string& name, unsigned parts);

	// Cliffs, and stones in the woods.
	SurfaceImages PaintRock(bool red, std::uint32_t seed);

	// Materials/<name>.swimmat with its pictures, Textures/<name> Color.jpg and so on: those that
	// `parts` says are in what `paint` returns.
	void AddSurface(Swim::AssetBaker::Baker& baker, const std::string& name, unsigned parts, std::function<SurfaceImages()> paint, Engine::MaterialAsset material = {});

	// The pictures of a palette: <path>Color.png, <path>Surface.png and, for one that glows, <path>Glow.png.
	void AddPalette(Swim::AssetBaker::Baker& baker, const std::string& path, std::function<Engine::Procedural::PaletteImages()> make, bool glows = true);

	// The material that shows such a palette.
	Engine::MaterialAsset PaletteMaterial(const std::string& path, float glow = 0.0f);

} // namespace TakedownRush::Bake
