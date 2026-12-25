#include "Engine/Runtime/Procedural/PreparedContent.h"

#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace Engine::Procedural
{

	namespace
	{

		PreparedMaterial::Image PrepareImage(const std::string& name, const TextureImage* image, const std::vector<std::uint8_t>* pixels, int size, bool srgb, bool mips, std::uint32_t levels = 32)
		{
			if (image)
			{
				return { name, Engine::MakeTextureAsset(static_cast<std::uint32_t>(image->Width), static_cast<std::uint32_t>(image->Height),
								   std::span<const std::uint8_t>(image->Pixels), srgb, mips, levels) };
			}

			if (pixels)
			{
				return { name, Engine::MakeTextureAsset(static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(size), std::span<const std::uint8_t>(*pixels), srgb, mips) };
			}

			return {};
		}

		TextureHandle Publish(Engine::RenderServices& render, PreparedMaterial::Image& image)
		{
			return image.Name.empty() ? TextureHandle{} : render.Meshes->RegisterTexture(image.Name, std::move(image.Asset));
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

	} // namespace

	PreparedMaterial PrepareMaterial(const MaterialSpec& spec)
	{
		PreparedMaterial out;
		Engine::MaterialDesc& desc = out.Desc;
		desc.Name = spec.Name;
		desc.BaseColor = { spec.Tint.r, spec.Tint.g, spec.Tint.b, 1.0f };
		desc.Metallic = spec.Metallic;
		desc.Roughness = spec.Roughness;
		desc.Emissive = { spec.EmissiveFactor.r, spec.EmissiveFactor.g, spec.EmissiveFactor.b };
		desc.PointSampled = spec.PointSampled;
		desc.Atlas = spec.Cells > 0;
		desc.DoubleSided = spec.DoubleSided;
		desc.Rain = spec.Masked ? Engine::SurfaceRain::None : spec.Body ? Engine::SurfaceRain::Body : Engine::SurfaceRain::World;

		if (spec.Masked)
		{
			desc.Blend = Engine::MaterialBlend::Masked;
			desc.AlphaCutoff = spec.Cutoff;
		}

		desc.NormalScale = spec.NormalScale;
		desc.Water = spec.Water;
		desc.WaterFlow = spec.Flow;
		desc.LandTile = spec.LandTile;
		desc.CarPaint = spec.CarPaint;
		desc.PaintEffect = { spec.PaintEffect.r, spec.PaintEffect.g, spec.PaintEffect.b, spec.PaintEffect.a };
		// Down to 8 texels a cell: any fewer and the blend at its rim reaches the next one.
		const auto levelsOf = [&](const TextureImage* image) { return spec.Cells > 0 && image ? static_cast<std::uint32_t>(std::max(1, static_cast<int>(std::log2(static_cast<float>(image->Width / spec.Cells))) - 2)) : 32u; };
		out.Color = PrepareImage(spec.Name + "/color", spec.Color, spec.ColorPixels, spec.PixelsSize, true, spec.Mips, levelsOf(spec.Color));
		out.Surface = PrepareImage(spec.Name + "/surface", spec.Surface, spec.SurfacePixels, spec.PixelsSize, false, spec.Mips, levelsOf(spec.Surface));
		out.Emissive = PrepareImage(spec.Name + "/emissive", spec.Emissive, spec.EmissivePixels, spec.PixelsSize, true, spec.Mips, levelsOf(spec.Emissive));
		out.Normal = PrepareImage(spec.Name + "/normal", spec.Normal, nullptr, 0, false, spec.Mips);
		return out;
	}

	std::uint32_t RegisterMaterial(Engine::RenderServices& render, PreparedMaterial material)
	{
		material.Desc.BaseColorTexture = Publish(render, material.Color);
		material.Desc.MetallicRoughnessTexture = Publish(render, material.Surface);
		material.Desc.EmissiveTexture = Publish(render, material.Emissive);
		material.Desc.NormalTexture = Publish(render, material.Normal);
		return Upsert(render, material.Desc);
	}

	std::uint32_t MakeMaterial(Engine::RenderServices& render, const MaterialSpec& spec)
	{
		return RegisterMaterial(render, PrepareMaterial(spec));
	}

	std::uint32_t MakeColorMaterial(Engine::RenderServices& render, const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive, bool transparent, float alpha)
	{
		return RegisterMaterial(render, PrepareColorMaterial(name, color, metallic, roughness, emissive, transparent, alpha));
	}

	PreparedMaterial PrepareColorMaterial(const std::string& name, const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive,
		bool transparent, float alpha)
	{
		PreparedMaterial out;
		Engine::MaterialDesc& desc = out.Desc;
		desc.Name = name;
		desc.BaseColor = { color.r, color.g, color.b, alpha };
		desc.Metallic = metallic;
		desc.Roughness = roughness;
		desc.Emissive = { emissive.r, emissive.g, emissive.b };
		desc.Blend = transparent ? Engine::MaterialBlend::Transparent : Engine::MaterialBlend::Opaque;
		desc.DoubleSided = transparent;
		return out;
	}

	MeshHandle RegisterMesh(Engine::RenderServices& render, const std::string& name, const FlatMesh& mesh, float tileMetres)
	{
		return render.Meshes->Register(name, mesh.ToMeshData(tileMetres));
	}

	PreparedMesh PrepareMesh(std::string name, const FlatMesh& mesh, float tileMetres)
	{
		return { std::move(name), Engine::ProceduralMeshes::ToMeshAsset(mesh.ToMeshData(tileMetres)) };
	}

} // namespace Engine::Procedural
