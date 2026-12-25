#pragma once

#include "City/ManCatCity.h"

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Tools/AssetBaker/AssetBaker.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// ManCatBaker makes the assets of Man Cat that code works out: the city, its people, what they
// throw, the sky. None of this is in the game, which loads the files (docs/Baking.md).
namespace ManCat::Bake
{

	enum class CityMaterial : std::uint8_t
	{
		Brick,
		Concrete,
		Glass,
		Roof,
		Stone,
		Asphalt,
		Sidewalk,
		Metal,
		Wood,
		ContainerRed,
		ContainerBlue,
		ContainerGreen,
		LampGlow,
		ClockFace,
		Skyline,
		Mountains,
		Seawall,
		Lantern,
		Signs,
	};

	struct CityLight
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Color{ 1.0f };
		float Intensity = 100.0f;
		float Range = 12.0f;
	};

	// One block, the square, the docks: a model, and what stands with it in the scene.
	struct CitySet
	{
		std::string Name;
		glm::vec3 Origin{ 0.0f }; // Of the model; all else is in the world.
		std::map<CityMaterial, Engine::ProceduralMeshes::MeshData> Meshes;
		std::vector<Box> Solids;
		std::vector<CityLight> Lights;
		std::vector<glm::vec3> Steam;
		std::vector<glm::vec3> Fires;
		std::vector<Perch> Perches;
	};

	struct SignText
	{
		std::string Text;
		glm::vec3 Colour{ 1.0f };
	};

	inline constexpr std::size_t SignColumns = 4; // Of the sheet with all the signs.

	struct City
	{
		std::vector<CitySet> Sets;
		std::vector<SignText> Signs;
	};

	const City& GetCity();

	std::string GetModelPath(const std::string& set);

	void AddCityArt(Swim::AssetBaker::Baker& baker);

	void AddCityModels(Swim::AssetBaker::Baker& baker);

	void AddCast(Swim::AssetBaker::Baker& baker);

	void AddMoves(Swim::AssetBaker::Baker& baker);

	void AddProps(Swim::AssetBaker::Baker& baker);

	void AddSky(Swim::AssetBaker::Baker& baker);

	void AddMaterial(Swim::AssetBaker::Baker& baker, const std::string& path, const Engine::MaterialAsset& material);

	// One colour, no pictures. Linear.
	Engine::MaterialAsset Plain(const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive = glm::vec3(0.0f));

} // namespace ManCat::Bake
