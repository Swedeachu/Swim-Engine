#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Prefab.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/SceneShapes.h"

#include <map>

// The corner of a caged street pitch at night that the captains stand on in the menus.
namespace SuperStrikers::Bake
{

	namespace
	{

		// Boxes and round bars, lumped together by material.
		class Solids
		{

		  public:

			void Box(const char* material, const glm::vec3& centre, const glm::vec3& size) { Add(material, Engine::ProceduralMeshes::MakeBox(), centre, size); }

			void Bar(const char* material, const glm::vec3& centre, const glm::vec3& size) { Add(material, Engine::ProceduralMeshes::MakeCylinder(0.5f, 1.0f, 40), centre, size); }

			const std::map<std::string, MeshData>& Get() const { return meshes; }

		  private:

			void Add(const char* material, const MeshData& shape, const glm::vec3& centre, const glm::vec3& size)
			{
				MeshData& mesh = meshes[material];
				const auto first = static_cast<std::uint32_t>(mesh.Vertices.size());

				for (auto corner : shape.Vertices)
				{
					for (int axis = 0; axis < 3; ++axis)
					{
						corner.Position[axis] = corner.Position[axis] * size[axis] + centre[axis];
					}

					mesh.Vertices.push_back(corner);
				}

				for (const std::uint32_t index : shape.Indices)
				{
					mesh.Indices.push_back(first + index);
				}
			}

			std::map<std::string, MeshData> meshes;

		};

		Solids MakePitch()
		{
			Solids out;
			out.Box("Ground", { 0.0f, -0.5f, 0.0f }, { 70.0f, 1.0f, 60.0f });
			// The goal line and the box in front of it.
			out.Box("Paint", { 0.0f, 0.004f, -3.6f }, { 26.0f, 0.01f, 0.12f });
			out.Box("Paint", { 0.0f, 0.004f, 3.2f }, { 12.0f, 0.01f, 0.12f });

			for (const float x : { -6.0f, 6.0f })
			{
				out.Box("Paint", { x, 0.004f, -0.2f }, { 0.12f, 0.01f, 6.7f });
			}

			return out;
		}

		// Off to the side of whoever stands in front.
		Solids MakeGoal()
		{
			Solids out;

			for (const float x : { -2.4f, 2.4f })
			{
				out.Bar("Post", { x, 1.15f, -3.6f }, { 0.12f, 2.3f, 0.12f });
				out.Box("Steel", { x, 0.05f, -4.3f }, { 0.06f, 0.06f, 1.4f });
			}

			out.Box("Post", { 0.0f, 2.3f, -3.6f }, { 4.92f, 0.12f, 0.12f });
			return out;
		}

		// The boards, and the cage on top of them.
		Solids MakeCage()
		{
			Solids out;
			out.Box("Boards", { 0.0f, 0.6f, -5.2f }, { 34.0f, 1.2f, 0.16f });

			for (int i = 0; i <= 56; ++i)
			{
				const float wide = i % 8 == 0 ? 0.11f : 0.03f;
				out.Bar("Steel", { -14.0f + 0.5f * static_cast<float>(i), 3.1f, -5.2f }, { wide, 3.8f, wide });
			}

			for (const float y : { 1.26f, 3.1f, 4.95f })
			{
				out.Box("Steel", { 0.0f, y, -5.2f }, { 28.4f, 0.07f, 0.07f });
			}

			return out;
		}

		// The backs of houses, a few windows still lit.
		Solids MakeHouses()
		{
			constexpr struct
			{
				float X, Width, Height, Z;
			} houses[] = { { -17.0f, 8.0f, 13.0f, -22.0f }, { -8.5f, 7.0f, 9.5f, -24.0f }, { -1.0f, 6.5f, 14.5f, -26.0f }, { 6.5f, 7.0f, 10.5f, -23.0f }, { 14.5f, 8.0f, 15.0f, -25.0f } };
			Solids out;
			int turn = 0;

			for (const auto& one : houses)
			{
				out.Box("House", { one.X, one.Height * 0.5f, one.Z }, { one.Width, one.Height, 4.0f });

				for (float y = 2.2f; y < one.Height - 1.0f; y += 2.1f)
				{
					for (float x = -one.Width * 0.5f + 1.0f; x < one.Width * 0.5f - 0.5f; x += 1.5f)
					{
						if ((turn = turn * 73 % 997 + 11) % 5 == 0)
						{
							out.Box("Window", { one.X + x, y, one.Z + 2.01f }, { 0.62f, 0.95f, 0.04f });
						}
					}
				}
			}

			return out;
		}

		Solids MakeFloodlight(float x)
		{
			Solids out;
			out.Bar("Steel", { x, 4.5f, -8.0f }, { 0.22f, 9.0f, 0.22f });

			for (int i = 0; i < 6; ++i)
			{
				out.Box("Flood", { x + 0.72f * static_cast<float>(i % 3 - 1), 8.6f + 0.62f * static_cast<float>(i / 3), -7.8f }, { 0.58f, 0.46f, 0.12f });
			}

			return out;
		}

		struct Thing
		{
			std::string Name;
			std::string File;
			Solids Shape;
		};

		std::vector<Thing> MakeThings()
		{
			// Both floodlights are the same model.
			return { { "Pitch", "Pitch", MakePitch() }, { "Goal", "Goal", MakeGoal() }, { "Cage", "Cage", MakeCage() }, { "Houses", "Houses", MakeHouses() }, { "Floodlight Left", "Floodlight", MakeFloodlight(-11.0f) },
				{ "Floodlight Right", "Floodlight", MakeFloodlight(11.0f) } };
		}

		std::string FileOf(const Thing& thing) { return "Models/Showcase/" + thing.File + ".glb"; }

		void AddLamp(PrefabWriter& prefab, std::uint64_t parent, const char* name, const glm::vec3& position, const glm::vec3& colour, float intensity)
		{
			Engine::Light light;
			light.Color = colour;
			light.Intensity = intensity;
			light.Range = 24.0f;
			light.CastShadows = true;
			prefab.Put(prefab.Add(parent, name, Engine::Transform(position, glm::vec3(1.0f))), "Light", light);
		}

		std::vector<std::byte> WriteStreet()
		{
			PrefabWriter prefab;
			const std::uint64_t root = prefab.Add(0, "Street");

			for (const Thing& thing : MakeThings())
			{
				Foot foot;

				for (const auto& [material, mesh] : thing.Shape.Get())
				{
					foot.Add(mesh.Vertices);
				}

				prefab.Put(prefab.Add(root, thing.Name, Engine::Transform(foot.Get(), glm::vec3(1.0f))), "Model", Engine::ModelShape{ .File = { FileOf(thing) }, .Fixed = true });
			}

			// A strong lamp and a weak one beside the camera, for faces.
			AddLamp(prefab, root, "Key Light", { -2.8f, 3.8f, 5.2f }, { 1.0f, 0.95f, 0.88f }, 3200.0f);
			AddLamp(prefab, root, "Fill Light", { 4.2f, 3.0f, 5.4f }, { 0.82f, 0.9f, 1.0f }, 1100.0f);
			return prefab.Write("Street");
		}

	} // namespace

	void AddShowcase(Swim::AssetBaker::Baker& baker)
	{
		constexpr struct
		{
			const char* Name;
			glm::vec3 Color;
			float Metallic, Roughness;
			glm::vec3 Emissive{ 0.0f };
		} looks[] = {
			{ "Ground", { 0.055f, 0.055f, 0.06f }, 0.0f, 0.42f },
			{ "Paint", { 0.62f, 0.6f, 0.55f }, 0.0f, 0.7f },
			{ "Boards", { 0.075f, 0.07f, 0.085f }, 0.0f, 0.75f },
			{ "Steel", { 0.3f, 0.3f, 0.33f }, 1.0f, 0.42f },
			{ "Post", { 0.78f, 0.77f, 0.72f }, 0.0f, 0.35f },
			{ "House", { 0.03f, 0.028f, 0.035f }, 0.0f, 0.95f },
			{ "Window", glm::vec3(0.02f), 0.0f, 0.6f, { 1.9f, 1.15f, 0.45f } },
			{ "Flood", glm::vec3(0.02f), 0.0f, 0.6f, { 13.0f, 12.0f, 10.5f } },
		};

		for (const auto& look : looks)
		{
			Engine::MaterialAsset material;
			material.BaseColor = glm::vec4(look.Color, 1.0f);
			material.Metallic = look.Metallic;
			material.Roughness = look.Roughness;
			material.Emissive = look.Emissive;
			AddMaterial(baker, "Materials/Showcase/" + std::string(look.Name) + ".swimmat", material);
		}

		for (const Thing& thing : MakeThings())
		{
			if (thing.Name == "Floodlight Right")
			{
				continue;
			}

			baker.AddModel(FileOf(thing),
				[thing](Swim::AssetBaker::ModelBuilder& model)
				{
					for (const auto& [material, mesh] : thing.Shape.Get())
					{
						model.AddNode(material, model.AddMesh(material, mesh, model.AddMaterial("Materials/Showcase/" + material + ".swimmat")));
					}
				});
		}

		baker.AddFile("Prefabs/Showcase/Street.swimprefab", WriteStreet);
	}

} // namespace SuperStrikers::Bake
