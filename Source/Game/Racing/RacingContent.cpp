#include "Game/Racing/RacingContent.h"

#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Game/Racing/CarModel.h"

#include <glm/gtc/matrix_transform.hpp>

#include <map>
#include <span>

namespace Game::Racing
{

	namespace
	{

		TextureHandle Texture(Engine::RenderServices& render, const std::string& name, const TextureImage* image, const std::vector<std::uint8_t>* pixels,
			int size, bool srgb, bool mips)
		{
			if (image)
			{
				return render.Meshes->RegisterTexture(name, static_cast<std::uint32_t>(image->Width), static_cast<std::uint32_t>(image->Height),
					std::span<const std::uint8_t>(image->Pixels), srgb, mips);
			}

			if (pixels)
			{
				return render.Meshes->RegisterTexture(name, static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(size), std::span<const std::uint8_t>(*pixels),
					srgb, mips);
			}

			return {};
		}

		std::uint32_t Upsert(Engine::RenderServices& render, const Engine::MaterialDesc& desc)
		{
			const std::uint32_t existing = render.Materials->FindByName(desc.Name);

			if (existing != render.Materials->GetDefault() && render.Materials->Find(existing))
			{
				render.Materials->Update(existing, desc);
				return existing;
			}

			return render.Materials->Create(desc);
		}

		std::map<BodyStyle, CarMeshes>& CarCache()
		{
			static std::map<BodyStyle, CarMeshes> cache;
			return cache;
		}

		std::map<std::string, std::uint32_t>& MaterialCache()
		{
			static std::map<std::string, std::uint32_t> cache;
			return cache;
		}

		const char* StyleKey(BodyStyle style)
		{
			static const char* names[] = { "hatch", "coupe", "muscle", "super", "hotrod", "monster", "pickup", "rally", "gt", "interceptor", "sedan", "van", "bus",
				"truck", "taxi" };
			const int i = static_cast<int>(style);
			return i >= 0 && i < static_cast<int>(BodyStyle::Count) ? names[i] : "car";
		}

	} // namespace

	std::uint32_t MakeMaterial(Engine::RenderServices& render, const MaterialSpec& spec)
	{
		Engine::MaterialDesc desc;
		desc.Name = spec.Name;
		desc.BaseColor = { spec.Tint.r, spec.Tint.g, spec.Tint.b, 1.0f };
		desc.Metallic = spec.Metallic;
		desc.Roughness = spec.Roughness;
		desc.Emissive = { spec.EmissiveFactor.r, spec.EmissiveFactor.g, spec.EmissiveFactor.b };
		desc.PointSampled = spec.PointSampled;
		desc.DoubleSided = spec.DoubleSided;
		desc.BaseColorTexture = Texture(render, spec.Name + "/color", spec.Color, spec.ColorPixels, spec.PixelsSize, true, spec.Mips);
		desc.MetallicRoughnessTexture = Texture(render, spec.Name + "/surface", spec.Surface, spec.SurfacePixels, spec.PixelsSize, false, spec.Mips);
		desc.EmissiveTexture = Texture(render, spec.Name + "/emissive", spec.Emissive, spec.EmissivePixels, spec.PixelsSize, true, spec.Mips);
		return Upsert(render, desc);
	}

	std::uint32_t MakeColorMaterial(Engine::RenderServices& render, const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive, bool transparent, float alpha)
	{
		Engine::MaterialDesc desc;
		desc.Name = name;
		desc.BaseColor = { color.r, color.g, color.b, alpha };
		desc.Metallic = metallic;
		desc.Roughness = roughness;
		desc.Emissive = { emissive.r, emissive.g, emissive.b };
		desc.Blend = transparent ? Engine::MaterialBlend::Transparent : Engine::MaterialBlend::Opaque;
		desc.DoubleSided = transparent;
		return Upsert(render, desc);
	}

	MeshHandle RegisterMesh(Engine::RenderServices& render, const std::string& name, const FlatMesh& mesh, float tileMetres)
	{
		return render.Meshes->Register(name, mesh.ToMeshData(tileMetres));
	}

	const CarMeshes& GetCarMeshes(Engine::RenderServices& render, BodyStyle style)
	{
		auto& cache = CarCache();
		const auto found = cache.find(style);

		if (found != cache.end() && render.Meshes->Find(std::string("Racing/Car/") + StyleKey(style)))
		{
			return found->second;
		}

		const std::string base = std::string("Racing/Car/") + StyleKey(style);
		const FlatMesh body = BuildCarBody(style, false);
		CarMeshes meshes;
		meshes.Body = RegisterMesh(render, base, body);
		meshes.Wreck = RegisterMesh(render, base + "/wreck", CrumpleBody(body, style, 7u));
		meshes.WheelFront = RegisterMesh(render, base + "/wheelF", BuildWheel(style, false));
		meshes.WheelRear = RegisterMesh(render, base + "/wheelR", BuildWheel(style, true));
		return cache[style] = meshes;
	}

	glm::vec3 StripeFor(const glm::vec3& paint)
	{
		const float luminance = glm::dot(paint, glm::vec3(0.3f, 0.59f, 0.11f));
		return luminance > 0.45f ? glm::vec3(0.04f) : glm::vec3(0.95f, 0.95f, 0.92f);
	}

	namespace
	{

		std::uint32_t CarMaterial(Engine::RenderServices& render, const std::string& name, const glm::vec3& paint, const glm::vec3& stripe, bool brake)
		{
			auto& cache = MaterialCache();
			const auto found = cache.find(name);

			if (found != cache.end() && render.Materials->Find(found->second))
			{
				return found->second;
			}

			const PaletteImages images = MakeCarPalette(paint, stripe, brake);
			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &images.Color;
			spec.Surface = &images.Surface;
			spec.Emissive = &images.Emissive;
			spec.EmissiveFactor = glm::vec3(brake ? 9.0f : 6.0f);
			spec.Metallic = 1.0f;
			spec.Roughness = 1.0f;
			const std::uint32_t id = MakeMaterial(render, spec);
			cache[name] = id;
			return id;
		}

	} // namespace

	std::uint32_t GetCarMaterial(Engine::RenderServices& render, const std::string& key, const glm::vec3& paint, const glm::vec3& stripe)
	{
		return CarMaterial(render, "Racing/Paint/" + key, paint, stripe, false);
	}

	std::uint32_t GetCarBrakeMaterial(Engine::RenderServices& render, const std::string& key, const glm::vec3& paint, const glm::vec3& stripe)
	{
		return CarMaterial(render, "Racing/Paint/" + key + "/brake", paint, stripe, true);
	}

	const TrafficMeshes& GetTrafficMeshes(Engine::RenderServices& render, BodyStyle style)
	{
		static std::map<BodyStyle, TrafficMeshes> cache;
		const std::string base = std::string("Racing/Traffic/") + StyleKey(style);
		const auto found = cache.find(style);

		if (found != cache.end() && render.Meshes->Find(base))
		{
			return found->second;
		}

		const FlatMesh body = BuildCarBody(style, true);
		TrafficMeshes meshes;
		meshes.Body = RegisterMesh(render, base, body);
		meshes.Wreck = RegisterMesh(render, base + "/wreck", CrumpleBody(body, style, 11u));
		meshes.Bare = RegisterMesh(render, base + "/bare", BuildCarBody(style, false));
		meshes.WheelFront = RegisterMesh(render, base + "/wheelF", BuildWheel(style, false));
		meshes.WheelRear = RegisterMesh(render, base + "/wheelR", BuildWheel(style, true));
		return cache[style] = meshes;
	}

	std::uint32_t GetTrafficMaterial(Engine::RenderServices& render, int index)
	{
		static const glm::vec3 paints[TrafficPaintCount] = {
			{ 0.42f, 0.44f, 0.46f }, // Gunmetal.
			{ 0.62f, 0.6f, 0.55f },	 // Faded beige.
			{ 0.2f, 0.26f, 0.38f },	 // Navy.
			{ 0.45f, 0.12f, 0.1f },	 // Oxblood.
			{ 0.25f, 0.33f, 0.22f }, // Olive.
			{ 0.78f, 0.77f, 0.72f }, // Dirty white.
			{ 0.1f, 0.1f, 0.11f },	 // Black.
			{ 0.55f, 0.47f, 0.3f },	 // Bronze-brown.
			{ 0.35f, 0.42f, 0.5f },	 // Slate blue.
			{ 0.6f, 0.52f, 0.18f },	 // Mustard.
		};
		const int i = ((index % TrafficPaintCount) + TrafficPaintCount) % TrafficPaintCount;
		const glm::vec3 paint = paints[i];
		return GetCarMaterial(render, "traffic" + std::to_string(i), paint, paint * 0.7f);
	}

	MeshHandle GetDebrisMesh(Engine::RenderServices& render, int kind)
	{
		const std::string name = "Racing/Debris/" + std::to_string(kind % 4);

		if (auto existing = render.Meshes->Find(name))
		{
			return existing;
		}

		return RegisterMesh(render, name, BuildDebrisPanel(kind));
	}

	MeshHandle GetTrophyMesh(Engine::RenderServices& render, int place)
	{
		const int swatch = place <= 0 ? SwGold : (place == 1 ? SwSilver : SwBronze);
		const std::string name = "Racing/Trophy/" + std::to_string(place);

		if (auto existing = render.Meshes->Find(name))
		{
			return existing;
		}

		return RegisterMesh(render, name, BuildTrophy(swatch));
	}

	MeshHandle GetCubeMesh(Engine::RenderServices& render)
	{
		return render.Meshes->Get(Engine::BuiltinMesh::Cube);
	}

	std::uint32_t GetTrophyMaterial(Engine::RenderServices& render)
	{
		return GetCarMaterial(render, "trophy", glm::vec3(0.9f, 0.1f, 0.1f), glm::vec3(1.0f));
	}

} // namespace Game::Racing
