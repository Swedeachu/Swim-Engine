#include "Tools/Bake/Bake.h"

#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Racing/RaceFiles.h"

#include <array>
#include <bit>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace TakedownRush::Bake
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
		material.Rain = Engine::MaterialRain::World;
		return material;
	}

	Swim::Tooling::Image ToImage(const Engine::Procedural::TextureImage& image)
	{
		return { static_cast<std::uint32_t>(image.Width), static_cast<std::uint32_t>(image.Height), image.Pixels };
	}

	Engine::ProceduralMeshes::MeshData Weld(const Engine::ProceduralMeshes::MeshData& mesh)
	{
		using Swim::Render::StandardVertex;
		// All but the tangent, of which only the side counts: those of single triangles differ a little
		// everywhere, and would keep every surface in pieces.
		constexpr std::size_t Numbers = 9;
		Engine::ProceduralMeshes::MeshData out;
		std::map<std::array<std::uint32_t, Numbers>, std::uint32_t> places;

		for (const std::uint32_t index : mesh.Indices)
		{
			const StandardVertex& vertex = mesh.Vertices[index];
			const float numbers[Numbers] = { vertex.Position[0], vertex.Position[1], vertex.Position[2], vertex.Normal[0], vertex.Normal[1], vertex.Normal[2], vertex.TexCoord0[0],
				vertex.TexCoord0[1], vertex.Tangent[3] };
			const auto [place, added] = places.try_emplace(std::bit_cast<std::array<std::uint32_t, Numbers>>(numbers), static_cast<std::uint32_t>(out.Vertices.size()));

			if (added)
			{
				out.Vertices.push_back(vertex);
			}

			out.Indices.push_back(place->second);
		}

		Engine::ProceduralMeshes::GenerateTangents(out);
		return out;
	}

	Engine::MaterialAsset WithPictures(Engine::MaterialAsset material, const std::string& name, unsigned parts)
	{
		const std::string path = "Textures/" + name;
		material.BaseColor = glm::vec4(1.0f);
		material.Roughness = 1.0f;
		material.Rain = Engine::MaterialRain::World;
		material.OcclusionStrength = 0.0f; // Red says nothing in what is painted here.
		material.BaseColorTexture.Path = path + " Color.jpg";
		material.NormalTexture.Path = parts & HasNormal ? path + " Normal.jpg" : "";
		material.SurfaceTexture.Path = parts & HasSurface ? path + " Surface.jpg" : "";
		material.EmissiveTexture.Path = parts & HasGlow ? path + " Glow.jpg" : "";
		return material;
	}

	void AddSurface(Swim::AssetBaker::Baker& baker, const std::string& name, unsigned parts, std::function<SurfaceImages()> paint, Engine::MaterialAsset material)
	{
		// All of them are painted for the first that is asked for, and forgotten after the last.
		struct Shared
		{
			std::mutex Lock;
			std::optional<SurfaceImages> Images;
			int Left = 0;
		};

		auto shared = std::make_shared<Shared>();
		const auto add = [&](const std::string& path, Engine::Procedural::TextureImage SurfaceImages::* which, int quality)
		{
			if (path.empty())
			{
				return;
			}

			++shared->Left;
			baker.AddPhoto(path,
				[shared, paint, which]
				{
					const std::lock_guard lock(shared->Lock);

					if (!shared->Images)
					{
						shared->Images = paint();
					}

					const Swim::Tooling::Image image = ToImage((*shared->Images).*which);

					if (--shared->Left == 0)
					{
						shared->Images.reset();
					}

					return image;
				},
				quality);
		};

		material = WithPictures(std::move(material), name, parts);
		add(material.BaseColorTexture.Path, &SurfaceImages::Color, 88);
		add(material.NormalTexture.Path, &SurfaceImages::Normal, 82); // Full of grain: half the size, and nobody sees it.
		add(material.SurfaceTexture.Path, &SurfaceImages::Surface, 82);
		add(material.EmissiveTexture.Path, &SurfaceImages::Glow, 88);
		AddMaterial(baker, "Materials/" + name + ".swimmat", material);
	}

	void AddPalette(Swim::AssetBaker::Baker& baker, const std::string& path, std::function<Engine::Procedural::PaletteImages()> make, bool glows)
	{
		baker.AddPicture(path + "Color.png", [make] { return ToImage(make().Color); });
		baker.AddPicture(path + "Surface.png", [make] { return ToImage(make().Surface); });

		if (glows)
		{
			baker.AddPicture(path + "Glow.png", [make] { return ToImage(make().Emissive); });
		}
	}

	Engine::MaterialAsset PaletteMaterial(const std::string& path, float glow)
	{
		Engine::MaterialAsset material;
		material.BaseColor = glm::vec4(1.0f);
		material.Metallic = 1.0f;
		material.Roughness = 1.0f;
		material.BaseColorTexture.Path = path + "Color.png";
		material.SurfaceTexture.Path = path + "Surface.png";
		material.OcclusionStrength = 0.0f; // The red of a palette says where there is lacquer.
		material.Sampling = Engine::MaterialSampling::Atlas;

		if (glow > 0.0f)
		{
			material.EmissiveTexture.Path = path + "Glow.png";
			material.Emissive = glm::vec3(1.0f);
			material.EmissiveStrength = glow;
		}

		return material;
	}

} // namespace TakedownRush::Bake

void Bake(Swim::AssetBaker::Baker& baker)
{
	using namespace TakedownRush;
	SetRaceFiles(Engine::ProjectFiles::FromFolder(baker.GetAssets().parent_path()));
	Bake::AddSounds(baker);
	Bake::AddCars(baker);
	Bake::AddPodium(baker);
	Bake::AddGarage(baker);
	Bake::AddEffects(baker);
	Bake::AddHud(baker);
	Bake::AddPlaces(baker);
	Bake::AddReel(baker);
}
