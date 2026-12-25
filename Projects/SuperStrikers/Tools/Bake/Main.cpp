#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Kit.h"
#include "GameFiles.h"

#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace SuperStrikers::Bake
{

	using Engine::Procedural::PreparedMaterial;

	namespace
	{

		// A painted material, made once by whichever of its files is asked for first.
		class Painted
		{

		  public:

			explicit Painted(std::function<PreparedMaterial()> make) : make(std::move(make)) {}

			const PreparedMaterial& Get()
			{
				std::call_once(once, [this] { made = make(); });
				return made;
			}

		  private:

			std::function<PreparedMaterial()> make;
			PreparedMaterial made;
			std::once_flag once;

		};

		// The picture as it was painted, without its smaller copies: cooking makes those again.
		Swim::Tooling::Image PictureOf(const PreparedMaterial::Image& image, const std::string& name)
		{
			if (image.Name.empty() || image.Asset.Payloads.empty())
			{
				throw std::runtime_error(name + " is not painted");
			}

			const auto& payload = image.Asset.Payloads.back();
			const std::size_t size = std::size_t(image.Asset.Width) * image.Asset.Height * 4;

			if (payload.Bytes.size() < size)
			{
				throw std::runtime_error(name + " is compressed already");
			}

			Swim::Tooling::Image out;
			out.Width = image.Asset.Width;
			out.Height = image.Asset.Height;
			out.Rgba.resize(size);
			std::memcpy(out.Rgba.data(), payload.Bytes.data(), size);
			return out;
		}

		Engine::MaterialAsset AssetOf(const Engine::MaterialDesc& desc)
		{
			Engine::MaterialAsset out;
			out.BaseColor = { desc.BaseColor[0], desc.BaseColor[1], desc.BaseColor[2], desc.BaseColor[3] };
			out.Metallic = desc.Metallic;
			out.Roughness = desc.Roughness;
			out.Emissive = { desc.Emissive[0], desc.Emissive[1], desc.Emissive[2] };
			out.Surface = desc.Blend == Engine::MaterialBlend::Opaque ? Engine::MaterialSurface::Opaque : desc.Blend == Engine::MaterialBlend::Masked ? Engine::MaterialSurface::CutOut : Engine::MaterialSurface::Transparent;
			out.DoubleSided = desc.DoubleSided;
			out.NormalStrength = desc.NormalScale;
			out.AlphaCutoff = desc.AlphaCutoff;
			out.Unlit = desc.Unlit;
			out.Sampling = desc.Atlas ? Engine::MaterialSampling::Atlas : Engine::MaterialSampling::Smooth;
			out.Rain = static_cast<Engine::MaterialRain>(desc.Rain);
			out.OcclusionStrength = desc.OcclusionStrength;
			out.Kind = desc.Water ? Engine::MaterialKind::Water : desc.LandTile > 0.0f ? Engine::MaterialKind::Land : Engine::MaterialKind::Standard;
			out.WaterFlow = desc.WaterFlow;
			out.LandTile = desc.LandTile > 0.0f ? desc.LandTile : out.LandTile;
			return out;
		}

		std::string Dump(const Engine::MaterialAsset& material)
		{
			static const auto types = []
			{
				auto made = std::make_unique<Engine::TypeRegistry>();
				Engine::RegisterEngineTypes(*made);
				return made;
			}();
			return Engine::DumpFields(types->Find("Material")->Read(&material));
		}

	} // namespace

	std::string Dump(const Art::BodyAsset& body)
	{
		Engine::TypeRegistry types;
		Art::RegisterBodyType(types);
		auto fields = types.Find("Body")->Read(&body);
		Engine::SetField(fields, Engine::DataTypeField, Engine::Value::MakeString("Body")); // As every data asset says.
		return Engine::DumpFields(fields);
	}

	std::string Dump(const NetAsset& net)
	{
		Engine::TypeRegistry types;
		RegisterNetType(types);
		return Engine::DumpFields(types.Find("Goal Net")->Read(&net));
	}

	MeshData Weld(MeshData mesh)
	{
		struct Hash
		{
			std::size_t operator()(const Swim::Render::StandardVertex& v) const { return std::hash<std::string_view>{}({ reinterpret_cast<const char*>(&v), sizeof(v) }); }
		};
		struct Same
		{
			bool operator()(const Swim::Render::StandardVertex& a, const Swim::Render::StandardVertex& b) const { return std::memcmp(&a, &b, sizeof(a)) == 0; }
		};
		std::unordered_map<Swim::Render::StandardVertex, std::uint32_t, Hash, Same> known;
		MeshData out;
		out.Indices.reserve(mesh.Indices.size());

		for (const std::uint32_t index : mesh.Indices)
		{
			const auto [found, fresh] = known.try_emplace(mesh.Vertices[index], static_cast<std::uint32_t>(out.Vertices.size()));

			if (fresh)
			{
				out.Vertices.push_back(mesh.Vertices[index]);
			}

			out.Indices.push_back(found->second);
		}

		return out;
	}

	Swim::Tooling::Image ToPicture(const Engine::Procedural::TextureImage& image)
	{
		Swim::Tooling::Image out;
		out.Width = static_cast<std::uint32_t>(image.Width);
		out.Height = static_cast<std::uint32_t>(image.Height);
		out.Rgba.resize(std::size_t(out.Width) * out.Height * 4);
		std::memcpy(out.Rgba.data(), image.Pixels.data(), out.Rgba.size());
		return out;
	}

	void AddMaterial(Swim::AssetBaker::Baker& baker, const std::string& path, const Engine::MaterialAsset& material)
	{
		baker.AddText(path, [material] { return Dump(material); });
	}

	void AddPainted(Swim::AssetBaker::Baker& baker, const std::string& name, const Pictures& pictures, std::function<PreparedMaterial()> make, const std::vector<std::string>& others)
	{
		const auto painted = std::make_shared<Painted>(std::move(make));
		const std::string base = "Textures/" + name;
		const std::string color = base + (pictures.Alpha ? " Color.png" : " Color.jpg");

		const auto describe = [painted, pictures, base, color, name]
		{
			const PreparedMaterial& made = painted->Get();

			// Said and painted have to agree, or a picture would be missing without a word.
			if (pictures.Color == made.Color.Name.empty() || pictures.Surface == made.Surface.Name.empty() || pictures.Normal == made.Normal.Name.empty() || pictures.Glow == made.Emissive.Name.empty())
			{
				throw std::runtime_error(name + " has other pictures than it says: it has" + (made.Color.Name.empty() ? "" : " Color") + (made.Surface.Name.empty() ? "" : " Surface") + (made.Normal.Name.empty() ? "" : " Normal") + (made.Emissive.Name.empty() ? "" : " Glow"));
			}

			Engine::MaterialAsset out = AssetOf(made.Desc);
			out.BaseColorTexture.Path = pictures.Color ? color : "";
			out.SurfaceTexture.Path = pictures.Surface ? base + " Surface.jpg" : "";
			out.NormalTexture.Path = pictures.Normal ? base + " Normal.jpg" : "";
			out.EmissiveTexture.Path = pictures.Glow ? base + " Glow.jpg" : "";
			return Dump(out);
		};
		baker.AddText("Materials/" + name + ".swimmat", describe);

		for (const std::string& other : others)
		{
			baker.AddText("Materials/" + other + ".swimmat", describe);
		}

		if (pictures.Color)
		{
			const auto paint = [painted, color] { return PictureOf(painted->Get().Color, color); };
			pictures.Alpha ? baker.AddPicture(color, paint) : baker.AddPhoto(color, paint, PhotoQuality);
		}

		if (pictures.Surface)
		{
			baker.AddPhoto(base + " Surface.jpg", [painted, base] { return PictureOf(painted->Get().Surface, base + " Surface"); }, PhotoQuality);
		}

		if (pictures.Normal)
		{
			baker.AddPhoto(base + " Normal.jpg", [painted, base] { return PictureOf(painted->Get().Normal, base + " Normal"); }, 95);
		}

		if (pictures.Glow)
		{
			baker.AddPhoto(base + " Glow.jpg", [painted, base] { return PictureOf(painted->Get().Emissive, base + " Glow"); }, PhotoQuality);
		}
	}

} // namespace SuperStrikers::Bake

void Bake(Swim::AssetBaker::Baker& baker)
{
	SuperStrikers::SetGameFiles(Engine::ProjectFiles::FromFolder(SWIM_PROJECT_FOLDER)); // The clubs' colours, the wrecks.
	SuperStrikers::Grounds::SetFontFolder(std::filesystem::path(SWIM_SDK_ASSETS) / "Fonts");
	SuperStrikers::Bake::AddGrounds(baker);
	SuperStrikers::Bake::AddPitches(baker);
	SuperStrikers::Bake::AddClubs(baker);
	SuperStrikers::Bake::AddCrowd(baker);
	SuperStrikers::Bake::AddCast(baker);
	SuperStrikers::Bake::AddMoves(baker);
	SuperStrikers::Bake::AddNets(baker);
	SuperStrikers::Bake::AddPitchThings(baker);
	SuperStrikers::Bake::AddShowcase(baker);
	SuperStrikers::Bake::AddInterface(baker);
}
