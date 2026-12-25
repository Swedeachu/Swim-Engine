#include "Tools/Bake/Bake.h"

#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <memory>

namespace ManCat::Bake
{

	void AddMaterial(Swim::AssetBaker::Baker& baker, const std::string& path, const Engine::MaterialAsset& material)
	{
		baker.AddText(path,
			[material]
			{
				static const auto types = []
				{
					auto made = std::make_unique<Engine::TypeRegistry>();
					Engine::RegisterEngineTypes(*made);
					return made;
				}();
				return Engine::DumpFields(types->Find("Material")->Read(&material));
			});
	}

	Engine::MaterialAsset Plain(const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive)
	{
		Engine::MaterialAsset material;
		material.BaseColor = glm::vec4(color, 1.0f);
		material.Metallic = metallic;
		material.Roughness = roughness;
		material.Emissive = emissive;
		return material;
	}

} // namespace ManCat::Bake

void Bake(Swim::AssetBaker::Baker& baker)
{
	using namespace ManCat::Bake;
	AddCityArt(baker);
	AddCityModels(baker);
	AddCast(baker);
	AddMoves(baker);
	AddProps(baker);
	AddSky(baker);
}
