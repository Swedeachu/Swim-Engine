#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"

#include "Engine/Systems/Renderer/GpuMaterials/GpuMaterialTable.h"
#include "Engine/Systems/Renderer/Materials/MaterialInstance.h"
#include "Engine/Systems/Renderer/Materials/MaterialTemplate.h"
#include "Engine/Systems/Renderer/Materials/StandardMaterial.h"
#include "Engine/Systems/Renderer/Residency/AssetResidencyService.h"
#include "Engine/Systems/Renderer/Resources/BindlessResourceTable.h"
#include "Engine/Logging/Log.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Engine
{

	namespace
	{

		std::uint32_t Flags(const MaterialDesc& desc)
		{
			namespace Pbr = Swim::Render::StandardPbr;
			std::uint32_t flags = 0;
			flags |= desc.Blend == MaterialBlend::Masked ? Pbr::FlagAlphaMask : 0u;
			flags |= desc.Blend == MaterialBlend::Transparent ? Pbr::FlagAlphaBlend : 0u;
			flags |= desc.DoubleSided ? Pbr::FlagDoubleSided : 0u;
			flags |= desc.PixelArt ? Pbr::FlagPixelArt : 0u;
			flags |= desc.PixelArt && desc.PixelArtSmooth ? Pbr::FlagPixelArtSmooth : 0u;
			flags |= desc.EmissiveShaded ? Pbr::FlagEmissiveShade : 0u;
			flags |= desc.Unlit ? Pbr::FlagUnlit : 0u;
			flags |= desc.Unlit && desc.EmissiveView.IsValid() ? Pbr::FlagScreen : 0u;
			flags |= desc.Rain == SurfaceRain::World ? Pbr::FlagRainWorld : 0u;
			flags |= desc.Rain == SurfaceRain::Body ? Pbr::FlagRainBody : 0u;
			flags |= desc.Water ? Pbr::FlagWater : 0u;
			flags |= desc.LandTile > 0.0f && !desc.Water && desc.Blend == MaterialBlend::Opaque ? Pbr::FlagLand : 0u;
			flags |= desc.CarPaint && !desc.EmissiveShaded ? Pbr::FlagCarPaint : 0u;
			return flags;
		}

		float Finite(float value, float fallback, float low, float high)
		{
			return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
		}

	} // namespace

	MaterialLibrary::MaterialLibrary(Swim::Render::GpuMaterialTable& tableValue,
		std::shared_ptr<const Swim::Render::MaterialTemplate> templateValue, Swim::Render::AssetResidencyService& residencyValue,
		std::uint32_t samplerIndex, std::uint32_t pointSamplerIndex, std::uint32_t pixelArtMinifiedSamplerIndex, std::uint32_t atlasSamplerIndex)
		: table(tableValue), materialTemplate(std::move(templateValue)), residency(residencyValue), sampler(samplerIndex),
		  pointSampler(pointSamplerIndex), pixelArtMinifiedSampler(pixelArtMinifiedSamplerIndex), atlasSampler(atlasSamplerIndex)
	{
		MaterialDesc fallback;
		fallback.Name = "Default";
		fallback.BaseColor = { 0.8f, 0.8f, 0.8f, 1.0f };
		defaultSet = Create(fallback);
	}

	MaterialLibrary::~MaterialLibrary() = default;

	void MaterialLibrary::SetRouter(Router value)
	{
		router = std::move(value);

		if (!router)
		{
			return;
		}

		for (auto& [set, entry] : entries)
		{
			router(set, ToParameters(entry.Desc));
		}
	}

	Swim::Render::StandardPbr::Parameters MaterialLibrary::ToParameters(const MaterialDesc& desc)
	{
		Swim::Render::StandardPbr::Parameters parameters;
		parameters.BaseColorFactor = desc.BaseColor;
		parameters.EmissiveFactor = desc.Emissive;
		parameters.MetallicFactor = desc.Metallic;
		parameters.RoughnessFactor = desc.Roughness;
		parameters.NormalScale = desc.NormalScale;
		parameters.OcclusionStrength = desc.OcclusionStrength;
		parameters.AlphaCutoff = desc.Water ? desc.WaterFlow : desc.LandTile > 0.0f && desc.Blend == MaterialBlend::Opaque ? desc.LandTile : desc.AlphaCutoff;
		parameters.Flags = Flags(desc);
		return parameters;
	}

	void MaterialLibrary::Write(Entry& entry, bool force)
	{
		const MaterialDesc& d = entry.Desc;
		const std::array<Swim::Assets::AssetHandle<Swim::Assets::TextureAsset>, 5> textures{ d.BaseColorTexture, d.MetallicRoughnessTexture,
			d.NormalTexture, d.EmissiveTexture, d.OcclusionTexture };
		std::array<std::uint32_t, 5> indices{};

		bool waiting = false;

		for (std::size_t i = 0; i < textures.size(); ++i)
		{
			const auto texture = textureResolver && textures[i].IsValid() ? textureResolver(textures[i]) : textures[i];
			indices[i] = texture.IsValid() ? residency.GetBindlessIndex(texture) : Swim::Render::BindlessResourceTable::FallbackIndex;
			waiting |= texture.IsValid() && indices[i] == Swim::Render::BindlessResourceTable::FallbackIndex;
		}

		entry.Waiting = waiting;

		// Live views stand in for the emissive and base colour textures.
		const auto viewed = [&](LiveViewHandle view)
		{
			return view.IsValid() && viewResolver ? viewResolver(view) : ViewTexture{};
		};
		const ViewTexture emissiveView = viewed(d.EmissiveView);
		const ViewTexture colorView = viewed(d.BaseColorView);
		// Black, not the white fallback, while there is no picture.
		const float emissiveScale = d.EmissiveView.IsValid() && emissiveView.Texture == 0 ? 0.0f : 1.0f;
		const float colorScale = d.BaseColorView.IsValid() && colorView.Texture == 0 ? 0.0f : 1.0f;
		const std::uint32_t viewSampler = std::max(emissiveView.Sampler, colorView.Sampler);

		if (d.EmissiveView.IsValid())
		{
			indices[3] = emissiveView.Texture;
		}

		if (d.BaseColorView.IsValid())
		{
			indices[0] = colorView.Texture;
		}

		if (!force && indices == entry.TextureIndices)
		{
			return;
		}

		entry.TextureIndices = indices;
		auto& instance = *entry.Instance;
		instance.SetVector("BaseColorFactor",
			std::array<float, 4>{ Finite(d.BaseColor[0], 1, 0, 1) * colorScale, Finite(d.BaseColor[1], 1, 0, 1) * colorScale,
				Finite(d.BaseColor[2], 1, 0, 1) * colorScale, Finite(d.BaseColor[3], 1, 0, 1) });
		instance.SetVector("EmissiveFactor",
			std::array<float, 3>{
				Finite(d.Emissive[0], 0, 0, 1e4f) * emissiveScale, Finite(d.Emissive[1], 0, 0, 1e4f) * emissiveScale,
				Finite(d.Emissive[2], 0, 0, 1e4f) * emissiveScale });
		instance.SetFloat("MetallicFactor", Finite(d.Metallic, 0, 0, 1));
		instance.SetFloat("RoughnessFactor", Finite(d.Roughness, 0.5f, 0, 1));
		instance.SetFloat("NormalScale", Finite(d.NormalScale, 1, 0, 10));
		instance.SetFloat("OcclusionStrength", Finite(d.OcclusionStrength, 1, 0, 1));
		instance.SetFloat("AlphaCutoff", d.Water ? Finite(d.WaterFlow, 0, 0, 20) : d.LandTile > 0.0f && d.Blend == MaterialBlend::Opaque ? Finite(d.LandTile, 8, 0.1f, 1000) : Finite(d.AlphaCutoff, 0.5f, 0, 1));
		instance.SetUint("Flags", Flags(d));
		instance.SetFloat("GlintIntensity", Finite(d.Glint, 0, 0, 8));
		instance.SetVector("OverlayColor",
			std::array<float, 4>{ Finite(d.Overlay[0], 0, 0, 1), Finite(d.Overlay[1], 0, 0, 1), Finite(d.Overlay[2], 0, 0, 1),
				Finite(d.Overlay[3], 0, 0, 1) });
		const std::array<float, 4>& effect = d.PaintEffect;
		instance.SetVector("EmissiveShade", d.CarPaint && !d.EmissiveShaded ?
			std::array<float, 4>{ Finite(effect[0], 0, 0, 1), Finite(effect[1], 0, 0, 1), Finite(effect[2], 0, 0, 1), Finite(effect[3], 0, 0, 1) } :
			std::array<float, 4>{ Finite(d.EmissiveShade[0], 1, -4, 4), Finite(d.EmissiveShade[1], 0, -4, 4), Finite(d.EmissiveShade[2], 0, -4, 4),
				Finite(d.EmissiveShade[3], 1, 0, 4) });
		instance.SetSampler("MaterialSampler", viewSampler != 0 ? viewSampler : d.PixelArt ? GetPixelArtSamplers() : (d.PointSampled ? pointSampler : d.Atlas && atlasSampler ? atlasSampler : sampler));
		// A texture that is not resident yet samples the white fallback (element 0), which
		// the shader treats as "no texture" for the base color and occlusion.
		instance.SetTexture("BaseColorTexture", indices[0]);
		instance.SetTexture("MetallicRoughnessTexture", indices[1]);
		instance.SetTexture("NormalTexture", indices[2]);
		instance.SetTexture("EmissiveTexture", indices[3]);
		instance.SetTexture("OcclusionTexture", indices[4]);
	}

	std::uint32_t MaterialLibrary::Create(const MaterialDesc& desc)
	{
		Entry entry;
		entry.Desc = desc;
		entry.Instance = std::make_shared<Swim::Render::MaterialInstance>(materialTemplate);
		entry.TextureIndices.fill(UINT32_MAX);
		Write(entry, true);

		if (entries.empty())
		{
			entry.Handle = table.Create(entry.Instance); // The default: a full table throws.
		}
		else if (auto handle = table.TryCreate(entry.Instance))
		{
			entry.Handle = *handle;
		}
		else
		{
			if (exhausted++ == 0)
			{
				const auto stats = table.GetStats();
				Logging::Write(Logging::Level::Warning,
					"[Render] The material table is full (" + std::to_string(stats.LiveMaterials) + " live, " +
						std::to_string(stats.RetiringMaterials) + " retiring of " + std::to_string(stats.Capacity) +
						" rows); new materials use the default until rows are released (logged once)");
			}

			return defaultSet;
		}

		const std::uint32_t set = table.GetIndex(entry.Handle);
		entries[set] = std::move(entry);
		Route(set, desc);
		return set;
	}

	std::uint32_t MaterialLibrary::GetCapacity() const
	{
		return table.GetStats().Capacity;
	}

	std::uint32_t MaterialLibrary::GetOrCreate(const MaterialDesc& desc)
	{
		if (!desc.Name.empty())
		{
			for (const auto& [set, entry] : entries)
			{
				if (entry.Desc.Name == desc.Name)
				{
					return set;
				}
			}
		}

		return Create(desc);
	}

	bool MaterialLibrary::Update(std::uint32_t materialSet, const MaterialDesc& desc)
	{
		const auto found = entries.find(materialSet);

		if (found == entries.end())
		{
			return false;
		}

		const bool rebin = Flags(found->second.Desc) != Flags(desc);
		found->second.Desc = desc;

		if (staging)
		{
			// The instance is in the table the frame uploads from: written when staging ends.
			stagedWrites.push_back(materialSet);
		}
		else
		{
			Write(found->second, true);
		}

		if (rebin)
		{
			Route(materialSet, desc);
		}

		return true;
	}

	bool MaterialLibrary::Release(std::uint32_t materialSet)
	{
		const auto found = entries.find(materialSet);

		if (found == entries.end() || materialSet == defaultSet)
		{
			return false;
		}

		if (staging)
		{
			stagedReleases.push_back(found->second.Handle);
		}
		else
		{
			table.Release(found->second.Handle);
		}

		entries.erase(found);
		return true;
	}

	const MaterialDesc* MaterialLibrary::Find(std::uint32_t materialSet) const
	{
		const auto found = entries.find(materialSet);
		return found == entries.end() ? nullptr : &found->second.Desc;
	}

	std::uint32_t MaterialLibrary::FindByName(std::string_view name) const
	{
		for (const auto& [set, entry] : entries)
		{
			if (entry.Desc.Name == name)
			{
				return set;
			}
		}

		return 0;
	}

	void MaterialLibrary::Route(std::uint32_t materialSet, const MaterialDesc& desc)
	{
		if (!router)
		{
			return;
		}

		if (staging)
		{
			stagedRoutes.push_back(materialSet); // The visibility bins are read by the frame.
		}
		else
		{
			router(materialSet, ToParameters(desc));
		}
	}

	void MaterialLibrary::SetStaging(bool value)
	{
		if (staging == value)
		{
			return;
		}

		staging = value;

		if (!staging)
		{
			ApplyStaged();
		}
	}

	void MaterialLibrary::ApplyStaged()
	{
		for (const auto handle : stagedReleases)
		{
			table.Release(handle);
		}

		stagedReleases.clear();

		// A set released (and created again) meanwhile is simply written or routed as it is now.
		for (const auto set : stagedWrites)
		{
			if (const auto found = entries.find(set); found != entries.end())
			{
				Write(found->second, true);
			}
		}

		stagedWrites.clear();

		if (router)
		{
			for (const auto set : stagedRoutes)
			{
				if (const auto found = entries.find(set); found != entries.end())
				{
					router(set, ToParameters(found->second.Desc));
				}
			}
		}

		stagedRoutes.clear();
	}

	void MaterialLibrary::Update()
	{
		// Materials waiting for a texture when a texture got its bindless index; every material
		// after a release; the rest in turn (a sixteenth a frame) for sixteen frames after any
		// texture or the resolver's mapping changed (a remapped texture), then not at all.
		const std::uint32_t turn = updates++ & 15u;
		const std::uint64_t resolved = residency.GetBindlessGeneration() + (resolverGeneration ? resolverGeneration() : 0);

		if (resolved != resolvedSeen || !resolverGeneration)
		{
			resolvedSeen = resolved;
			rotationLeft = 16;
		}

		const bool rotate = rotationLeft > 0;
		rotationLeft -= rotate ? 1u : 0u;
		const bool all = residency.GetReleaseCount() != releasesSeen;
		const bool registered = residency.GetBindlessGeneration() != generationSeen;
		releasesSeen = residency.GetReleaseCount();
		generationSeen = residency.GetBindlessGeneration();
		const std::uint64_t views = viewGeneration ? viewGeneration() : 0;
		const bool viewsChanged = views != viewsSeen;
		viewsSeen = views;

		for (auto& [set, entry] : entries)
		{
			if (all || (viewsChanged && (entry.Desc.EmissiveView.IsValid() || entry.Desc.BaseColorView.IsValid())) || (registered && entry.Waiting) || (rotate && (set & 15u) == turn))
			{
				Write(entry, false);
			}
		}
	}

} // namespace Engine
