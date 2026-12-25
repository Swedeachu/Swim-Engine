#include "Tools/Bake/Bake.h"

#include <string>
#include <utility>
#include <vector>

// What the garage of the car page is furnished with. Scenes/Menu.swimscene says what stands where and
// has the lamps.
namespace TakedownRush::Bake
{

	namespace
	{

		using Swim::AssetBaker::ModelBuilder;
		using Engine::Procedural::FlatMesh;

		std::string Material(const char* name) { return std::string("Materials/Garage/") + name + ".swimmat"; }

		void Add(ModelBuilder& model, const char* name, const FlatMesh& mesh, const char* material)
		{
			model.AddNode(name, model.AddMesh(name, Weld(mesh.ToMeshData()), model.AddMaterial(Material(material))));
		}

		// Round about the Y axis, from (radius, height) points.
		FlatMesh Turned(const std::vector<glm::vec2>& profile, int segments)
		{
			FlatMesh mesh;
			mesh.Lathe(profile, segments, 0);
			mesh.SmoothNormals(35.0f);
			return mesh;
		}

		void AddBox(Swim::AssetBaker::Baker& baker, const char* name, const glm::vec3& size, const char* material)
		{
			baker.AddModel(std::string("Models/Garage/") + name + ".glb",
				[=](ModelBuilder& model)
				{
					FlatMesh mesh;
					mesh.Box({ 0.0f, size.y * 0.5f, 0.0f }, size * 0.5f, glm::mat3(1.0f), 0);
					Add(model, name, mesh, material);
				});
		}

	} // namespace

	void AddGarage(Swim::AssetBaker::Baker& baker)
	{
		const std::pair<const char*, Engine::MaterialAsset> materials[] = {
			{ "Floor", Plain({ 0.12f, 0.115f, 0.11f }, 0.0f, 0.55f) },
			{ "Wall", Plain({ 0.2f, 0.19f, 0.17f }, 0.0f, 0.95f) },
			{ "Steel", Plain({ 0.35f, 0.35f, 0.37f }, 1.0f, 0.4f) },
			{ "Hazard", Plain({ 0.9f, 0.62f, 0.05f }, 0.0f, 0.7f) },
			{ "Rubber", Plain(glm::vec3(0.03f), 0.0f, 0.8f) },
			{ "Drum", Plain({ 0.45f, 0.12f, 0.06f }, 0.6f, 0.6f) },
			{ "Tube", Plain(glm::vec3(0.1f), 0.0f, 0.5f, { 6.0f, 5.0f, 4.0f }) },
			{ "Panel", Plain(glm::vec3(0.1f), 0.0f, 0.5f, { 16.0f, 16.5f, 17.5f }) },
			{ "Line", Plain(glm::vec3(0.1f), 0.0f, 0.5f, { 9.0f, 9.6f, 11.0f }) },
		};

		for (const auto& [name, material] : materials)
		{
			AddMaterial(baker, Material(name), material);
		}

		AddBox(baker, "Floor", { 60.0f, 1.0f, 60.0f }, "Floor");
		AddBox(baker, "Back Wall", { 40.0f, 10.0f, 0.5f }, "Wall");
		AddBox(baker, "Side Wall", { 0.5f, 10.0f, 30.0f }, "Wall");
		AddBox(baker, "Strip Light", { 0.3f, 0.08f, 9.0f }, "Tube");
		AddBox(baker, "Light Panel", { 3.4f, 2.6f, 0.2f }, "Panel");
		AddBox(baker, "Side Light Panel", { 0.2f, 1.2f, 12.0f }, "Panel");
		AddBox(baker, "Back Wall Light", { 14.0f, 0.09f, 0.08f }, "Line");
		AddBox(baker, "Side Wall Light", { 0.08f, 0.09f, 13.0f }, "Line");

		baker.AddModel("Models/Garage/Turntable.glb",
			[](ModelBuilder& model)
			{
				Add(model, "Deck", Turned({ { 3.1f, 0.0f }, { 3.1f, 0.105f }, { 3.085f, 0.12f }, { 0.0f, 0.12f } }, 96), "Steel");
				Add(model, "Edge", Turned({ { 3.4f, 0.0f }, { 3.4f, 0.03f }, { 3.39f, 0.04f }, { 3.09f, 0.04f } }, 96), "Hazard");
			});
		baker.AddModel("Models/Garage/Tyre.glb",
			[](ModelBuilder& model)
			{
				// Lying down, outside only: from the bore under it round to the bore on top, and down the bore.
				Add(model, "Tyre",
					Turned({ { 0.34f, 0.03f }, { 0.38f, 0.01f }, { 0.5f, 0.0f }, { 0.6f, 0.02f }, { 0.64f, 0.06f }, { 0.65f, 0.15f }, { 0.64f, 0.24f }, { 0.6f, 0.28f }, { 0.5f, 0.3f },
							   { 0.38f, 0.29f }, { 0.34f, 0.27f }, { 0.34f, 0.03f } },
						48),
					"Rubber");
			});
		baker.AddModel("Models/Garage/Oil Drum.glb",
			[](ModelBuilder& model)
			{
				std::vector<glm::vec2> side{ { 0.0f, 0.0f }, { 0.4f, 0.0f }, { 0.4f, 0.02f }, { 0.385f, 0.03f } };

				for (const float hoop : { 0.3f, 0.6f })
				{
					side.insert(side.end(), { { 0.385f, hoop - 0.025f }, { 0.4f, hoop - 0.01f }, { 0.4f, hoop + 0.01f }, { 0.385f, hoop + 0.025f } });
				}

				// The rim stands over the lid.
				side.insert(side.end(), { { 0.385f, 0.87f }, { 0.4f, 0.88f }, { 0.4f, 0.9f }, { 0.375f, 0.9f }, { 0.375f, 0.875f }, { 0.0f, 0.875f } });
				Add(model, "Drum", Turned(side, 40), "Drum");
			});
	}

} // namespace TakedownRush::Bake
