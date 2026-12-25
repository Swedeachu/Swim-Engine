#pragma once

#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Tools/AssetBaker/AssetBaker.h"

#include <glm/glm.hpp>

#include <string>

// Makes the files the chambers are furnished with: `PortalsBaker`, or Build > Make Assets.
namespace Portals::Bake
{

	Engine::MaterialAsset Plain(const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive = glm::vec3(0.0f));

	// Materials/<name>.swimmat.
	void AddMaterial(Swim::AssetBaker::Baker& baker, const std::string& name, const Engine::MaterialAsset& material);

	// One of those that were added so far. Throws when there is none of the name.
	const Engine::MaterialAsset& FindMaterial(const std::string& name);

	void AddPanes(Swim::AssetBaker::Baker& baker);	 // The walls' pictures, frost and ivy.
	void AddDevices(Swim::AssetBaker::Baker& baker); // The machines, the sentry, the bush.
	void AddFittings(Swim::AssetBaker::Baker& baker); // What the endless chambers are furnished with.
	void AddCaster(Swim::AssetBaker::Baker& baker);	 // What opens rifts.

} // namespace Portals::Bake
