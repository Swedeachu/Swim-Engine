#include "Tools/Bake/Bake.h"

#include "Chambers/PortalRules.h"
#include "Scenes/PortalEndlessShared.h"

#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <map>
#include <memory>
#include <string>

namespace Portals::Bake
{

	Engine::MaterialAsset Plain(const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive)
	{
		Engine::MaterialAsset material;
		material.BaseColor = glm::vec4(color, 1.0f);
		material.Metallic = metallic;
		material.Roughness = roughness;
		material.Emissive = emissive;
		return material;
	}

	namespace
	{

		// Filled before anything is baked, and only read after that.
		std::map<std::string, Engine::MaterialAsset>& Materials()
		{
			static std::map<std::string, Engine::MaterialAsset> materials;
			return materials;
		}

	} // namespace

	const Engine::MaterialAsset& FindMaterial(const std::string& name) { return Materials().at(name); }

	void AddMaterial(Swim::AssetBaker::Baker& baker, const std::string& name, const Engine::MaterialAsset& material)
	{
		Materials()[name] = material;
		baker.AddText("Materials/" + name + ".swimmat",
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

	namespace
	{

		void AddGlass(Swim::AssetBaker::Baker& baker, const std::string& name, const glm::vec3& color, float roughness, float opacity,
			const glm::vec3& emissive = glm::vec3(0.0f))
		{
			auto material = Plain(color, 0.0f, roughness, emissive);
			material.BaseColor.a = opacity;
			material.Surface = Engine::MaterialSurface::Transparent;
			AddMaterial(baker, name, material);
		}

		void AddMaterials(Swim::AssetBaker::Baker& baker)
		{
			using PortalEndlessDetail::BridgeColor;
			using PortalEndlessDetail::CubeColor;
			using PortalEndlessDetail::RayColor;

			// The chambers.
			AddMaterial(baker, "Coolant", Plain(glm::vec3(0.02f), 0.0f, 0.12f, { 0.3f, 0.16f, 1.5f }));
			AddMaterial(baker, "Lamp", Plain(glm::vec3(0.02f), 0.0f, 0.5f, { 4.6f, 5.0f, 5.4f }));
			AddMaterial(baker, "Steel", Plain({ 0.17f, 0.185f, 0.21f }, 1.0f, 0.36f));
			AddMaterial(baker, "Chamber Door", Plain({ 0.55f, 0.58f, 0.63f }, 1.0f, 0.32f));
			AddMaterial(baker, "Pipe", Plain({ 0.8f, 0.82f, 0.85f }, 0.0f, 0.3f));
			AddMaterial(baker, "Scenery Pipe", Plain({ 0.34f, 0.36f, 0.4f }, 1.0f, 0.4f));
			AddMaterial(baker, "Scenery Rust", Plain({ 0.36f, 0.15f, 0.06f }, 0.5f, 0.7f));

			// The devices.
			AddMaterial(baker, "Plate Bed", Plain({ 0.03f, 0.035f, 0.04f }, 0.0f, 0.7f));
			AddMaterial(baker, "Pad Flap", Plain({ 0.78f, 0.8f, 0.83f }, 0.0f, 0.3f));
			AddMaterial(baker, "Platform Pane", Plain({ 0.8f, 0.82f, 0.85f }, 0.0f, 0.3f));
			AddMaterial(baker, "Walkway", Plain({ 0.72f, 0.75f, 0.79f }, 0.6f, 0.35f));
			AddMaterial(baker, "Emitter Inside", Plain(glm::vec3(0.012f), 0.2f, 0.5f));
			AddMaterial(baker, "Updraft Grille", Plain({ 0.08f, 0.1f, 0.13f }, 1.0f, 0.4f));
			AddMaterial(baker, "Dispenser Blade", Plain({ 0.5f, 0.53f, 0.58f }, 1.0f, 0.3f));
			AddMaterial(baker, "Sentry", Plain({ 0.13f, 0.14f, 0.16f }, 0.5f, 0.4f));
			AddMaterial(baker, "Signal", Plain(glm::vec3(0.02f), 0.0f, 0.5f, glm::vec3(2.0f))); // Code gives it the signal's colour.
			AddMaterial(baker, "Bridge Slot", Plain(glm::vec3(0.02f), 0.0f, 0.5f, BridgeColor * 7.0f));
			AddMaterial(baker, "Bridge Light", Plain(glm::vec3(0.02f), 0.0f, 0.5f, BridgeColor * 2.5f));
			AddMaterial(baker, "Ray Lens", Plain(glm::vec3(0.02f), 0.0f, 0.5f, RayColor * 6.0f));
			AddGlass(baker, "Dispenser Glass", { 0.55f, 0.7f, 0.75f }, 0.06f, 0.16f);
			AddGlass(baker, "Vent Glass", { 0.6f, 0.8f, 0.7f }, 0.06f, 0.15f, PortalEndlessDetail::VentColor * 0.02f);

			// What can be carried. The ball and the block are in the lab's scene and belong to it.
			AddMaterial(baker, "Cube", Plain(CubeColor, 0.1f, 0.3f, CubeColor * 0.25f));
			AddMaterial(baker, "Coated Speed", Plain(Gel::ColorOf(Gel::Speed) * 0.9f, 0.0f, 0.08f, Gel::ColorOf(Gel::Speed) * 0.1f));
			AddMaterial(baker, "Coated Bounce", Plain(Gel::ColorOf(Gel::Bounce) * 0.9f, 0.0f, 0.08f, Gel::ColorOf(Gel::Bounce) * 0.1f));
			AddMaterial(baker, "Figure", Plain({ 0.85f, 0.42f, 0.16f }, 0.15f, 0.35f));

			// The rooms behind glass.
			AddMaterial(baker, "Room Wall", Plain({ 0.42f, 0.44f, 0.47f }, 0.0f, 0.8f));
			AddMaterial(baker, "Room Floor", Plain({ 0.07f, 0.085f, 0.11f }, 0.0f, 0.95f));
			AddMaterial(baker, "Room Wood", Plain({ 0.3f, 0.17f, 0.08f }, 0.0f, 0.55f));
			AddMaterial(baker, "Room Plastic", Plain({ 0.05f, 0.055f, 0.065f }, 0.1f, 0.5f));
			AddMaterial(baker, "Binder Red", Plain({ 0.3f, 0.07f, 0.05f }, 0.0f, 0.7f));
			AddMaterial(baker, "Binder Blue", Plain({ 0.07f, 0.13f, 0.26f }, 0.0f, 0.7f));
			AddMaterial(baker, "Leaves", Plain({ 0.08f, 0.26f, 0.06f }, 0.0f, 0.6f));
			AddGlass(baker, "Room Glass", { 0.5f, 0.65f, 0.72f }, 0.04f, 0.1f);
		}

	} // namespace

} // namespace Portals::Bake

void Bake(Swim::AssetBaker::Baker& baker)
{
	using namespace Portals::Bake;
	AddMaterials(baker);
	AddPanes(baker);
	AddDevices(baker);
	AddFittings(baker);
	AddCaster(baker);
}
