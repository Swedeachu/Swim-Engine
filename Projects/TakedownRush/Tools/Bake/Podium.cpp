#include "Tools/Bake/Bake.h"

#include "Tools/Bake/Generators/CarModel.h"

#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <map>
#include <string>

// The stage the winners stand on: three blocks, first in the middle, and the cup on its plinth. +Z
// looks at the crowd. Scenes/RacingPodium.cpp puts it on the start straight and the cars on top.
namespace TakedownRush::Bake
{

	namespace
	{

		class Stage
		{

		  public:

			void Box(const std::string& material, const glm::vec3& centre, const glm::vec3& size)
			{
				parts[material].Box(centre, size * 0.5f, glm::mat3(1.0f), 0);
			}

			// 1, 2 or 3 out of glowing bars, on the front of a block.
			void Number(const glm::vec3& centre, float height, int number)
			{
				const float w = height * 0.5f;
				const float t = height * 0.15f;
				const auto bar = [&](float x, float y, float width, float tall) { Box("Number", centre + glm::vec3(x, y, 0.0f), { width, tall, 0.08f }); };

				if (number == 1)
				{
					bar(0.0f, 0.0f, t * 1.3f, height);
					bar(-t * 1.0f, height * 0.5f - t, t, t);
					bar(0.0f, -height * 0.5f + t * 0.5f, t * 4.0f, t);
					return;
				}

				for (const float y : { -0.5f, 0.0f, 0.5f })
				{
					bar(0.0f, y * (height - t), w, t);
				}

				bar((w - t) * 0.5f, height * 0.25f, t, height * 0.5f);
				bar((w - t) * (number == 2 ? -0.5f : 0.5f), -height * 0.25f, t, height * 0.5f);
			}

			void AddTo(Swim::AssetBaker::ModelBuilder& model) const
			{
				for (const auto& [name, mesh] : parts)
				{
					model.AddNode(name, model.AddMesh(name, Weld(mesh.ToMeshData()), model.AddMaterial("Materials/Podium/" + name + ".swimmat")));
				}
			}

		  private:

			std::map<std::string, FlatMesh> parts;

		};

	} // namespace

	void AddPodium(Swim::AssetBaker::Baker& baker)
	{
		AddMaterial(baker, "Materials/Podium/Deck.swimmat", Plain({ 0.025f, 0.026f, 0.03f }, 0.1f, 0.22f));
		AddMaterial(baker, "Materials/Podium/Side.swimmat", Plain({ 0.55f, 0.035f, 0.02f }, 0.0f, 0.38f));
		AddMaterial(baker, "Materials/Podium/Steel.swimmat", Plain({ 0.42f, 0.43f, 0.45f }, 1.0f, 0.35f));
		AddMaterial(baker, "Materials/Podium/Trim.swimmat", Plain({ 0.9f, 0.5f, 0.05f }, 0.0f, 0.5f, { 5.0f, 2.3f, 0.25f }));
		AddMaterial(baker, "Materials/Podium/Number.swimmat", Plain(glm::vec3(0.9f), 0.0f, 0.5f, { 3.2f, 3.1f, 2.9f }));
		AddPalette(baker, "Textures/Podium/Trophy", [] { return MakeCarPalette({ 0.9f, 0.1f, 0.1f }, glm::vec3(1.0f), false, 0.1f); }, false);
		AddMaterial(baker, "Materials/Podium/Trophy.swimmat", PaletteMaterial("Textures/Podium/Trophy"));

		baker.AddModel("Models/Podium/Stage.glb",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				// Place 1 in the middle, 2 on its left, 3 on its right (as the camera faces them).
				constexpr std::array x{ 0.0f, -6.2f, 6.2f };
				constexpr std::array height{ 1.8f, 1.2f, 0.75f };
				Stage stage;

				for (std::size_t i = 0; i < x.size(); ++i)
				{
					const float h = height[i];
					// A painted box between steel posts, a glossy deck with a lit edge, down into the road
					// a little: that is not quite flat.
					stage.Box("Side", { x[i], h * 0.5f - 0.2f, 0.0f }, { 5.96f, h + 0.28f, 6.4f });
					stage.Box("Deck", { x[i], h - 0.05f, 0.0f }, { 6.1f, 0.1f, 6.6f });
					stage.Box("Trim", { x[i], h - 0.15f, 3.27f }, { 6.0f, 0.07f, 0.06f });
					stage.Box("Steel", { x[i], 0.07f, 3.24f }, { 6.0f, 0.14f, 0.1f });

					for (const float edge : { -1.0f, 1.0f })
					{
						stage.Box("Steel", { x[i] + edge * 2.93f, h * 0.5f - 0.1f, 3.22f }, { 0.12f, h, 0.12f });
					}

					stage.Number({ x[i], h * 0.5f - 0.03f, 3.24f }, h * 0.56f, static_cast<int>(i) + 1);
				}

				// The plinth in front of the winner.
				stage.Box("Deck", { 0.0f, 0.4f, 5.0f }, { 0.9f, 1.0f, 0.9f });
				stage.Box("Trim", { 0.0f, 0.86f, 5.0f }, { 0.96f, 0.05f, 0.96f });
				stage.AddTo(model);
				model.AddNode("Trophy", model.AddMesh("Trophy", Weld(BuildTrophy(SwGold).ToMeshData()), model.AddMaterial("Materials/Podium/Trophy.swimmat")), { 0.0f, 0.9f, 5.0f },
					glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.3f));
			});
	}

} // namespace TakedownRush::Bake
