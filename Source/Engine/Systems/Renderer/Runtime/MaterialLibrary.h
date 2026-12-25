#pragma once

#include "Engine/Assets/AssetHandle.h"
#include "Engine/Assets/TextureAsset.h"
#include "Engine/Systems/Renderer/Materials/StandardPbr.h"
#include "Engine/Systems/Renderer/Resources/GpuHandle.h"
#include "Engine/Systems/Renderer/Runtime/LiveViewHandle.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Swim::Render
{

	class AssetResidencyService;
	class GpuMaterialTable;
	class MaterialInstance;
	class MaterialTemplate;

} // namespace Swim::Render

namespace Engine
{

	enum class MaterialBlend : std::uint8_t
	{
		Opaque,
		Masked,		 // Alpha-tested at AlphaCutoff.
		Transparent, // Alpha-blended, sorted back to front, casts no shadow.
	};

	// How RenderSettings::Rain shows on a surface.
	enum class SurfaceRain : std::uint8_t
	{
		None,
		World, // Things that stand still: soaked and glossy, puddles with drop rings, rivulets down walls.
		Body,  // Things that move (characters, cars): a wet sheen that stays put on them.
	};

	// A standard metallic-roughness material as gameplay code describes it. Colors are
	// linear; Emissive is radiance (values above 1 bloom).
	struct MaterialDesc
	{
		std::string Name;
		std::array<float, 4> BaseColor{ 1, 1, 1, 1 };
		float Metallic = 0.0f;
		float Roughness = 0.5f;
		std::array<float, 3> Emissive{ 0, 0, 0 };
		MaterialBlend Blend = MaterialBlend::Opaque;
		float AlphaCutoff = 0.5f;
		bool DoubleSided = false;
		bool PointSampled = false; // Nearest texel filtering (pixel art); mips still blend.
		// Its textures are atlases of small cells: no anisotropic filtering, which at a low angle
		// reaches far enough along the surface to mix in the neighbouring cells.
		bool Atlas = false;
		// Opt-in pixel art: nearest texels at every distance, blending only between mips, with
		// gradients that stay smooth across merged tiles (PixelArtSampling.slang). Takes
		// precedence over PointSampled.
		bool PixelArt = false;
		// With PixelArt: trilinear 16x anisotropic filtering when minified instead (chosen per
		// pixel by the uv derivatives, the same on every backend). Softer up close on slanted
		// surfaces.
		bool PixelArtSmooth = false;
		float OcclusionStrength = 1.0f;
		float NormalScale = 1.0f;
		// Enchanted-style sheen (RenderSettings::Glint): 0 none, 1 full; e.g. lower for armour.
		float Glint = 0.0f;
		SurfaceRain Rain = SurfaceRain::None;
		// Moving water (opaque): waves and foam worked out in the shader, over texture coordinates of
		// 12 m to one with v downstream. NormalScale is how choppy it is, WaterFlow the current in m/s.
		bool Water = false;
		float WaterFlow = 0.0f;
		// Ground and rock (opaque) whose colour never shows its tile repeating: laid on from world
		// space at two sizes, LandTile metres to a tile. 0: by the mesh's texture coordinates.
		float LandTile = 0.0f;
		// Car paint (PaintSurface.slang): the colour at the edges, where a panel turns away from the
		// eye (linear), and how much metal flake (0..1). The red channel of the metal-rough texture
		// says where: 0 painted, 0.5 flake alone, 1 not paint. Not together with EmissiveShaded.
		bool CarPaint = false;
		std::array<float, 4> PaintEffect{ 0, 0, 0, 0 };
		// The base colour and emissive texels mixed toward rgb by a (a flat tint, such as a hit
		// flash); a 0 leaves them as they are.
		std::array<float, 4> Overlay{ 0, 0, 0, 0 };
		// When EmissiveShaded: the emission times (x + (1 - x)(1 + n.y) / 2 + y n.x^2 + z n.z^2) to the
		// power w, for the world normal n (a fixed light from above, so a model lit only by its
		// emission keeps its shape; w turns a display-referred shade linear).
		bool EmissiveShaded = false;
		// The surface shows its emission alone (and fog), skipping lights, shadows and the
		// environment: cheap for glowing or self-lit surfaces such as sky and weather sprites.
		bool Unlit = false;
		std::array<float, 4> EmissiveShade{ 1, 0, 0, 1 };
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> BaseColorTexture;
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> MetallicRoughnessTexture;
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> NormalTexture;
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> EmissiveTexture;
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> OcclusionTexture;
		// A live view's picture (LiveViews.h) in place of the emissive or base colour texture,
		// times Emissive or BaseColor; black until its first picture. A screen: Unlit, with
		// Emissive as its brightness. Not for Masked materials (a picture has no alpha).
		LiveViewHandle EmissiveView;
		LiveViewHandle BaseColorView;
	};

	// Material sets for GPU Scene objects (MeshRendererPart::MaterialSet): one
	// GpuMaterialTable row per material, textures resolved to bindless indices as they
	// become resident (the row is re-uploaded then), and every set routed to the right
	// visibility bins (Forward+ opaque/transparent, shadow opaque/masked/excluded)
	// through the routing callback. Owner thread only.
	//
	// While a pipelined frame renders (SetStaging(true), set by the renderer) every call
	// stays valid: Create and GetOrCreate return their set at once (the row is filled before
	// the table sees it), while Update, Release and the routing are staged and applied when
	// staging ends, before the next frame is extracted. Find and FindByName see the staged
	// state.
	class MaterialLibrary
	{

	  public:

		using Router = std::function<void(std::uint32_t materialSet, const Swim::Render::StandardPbr::Parameters& parameters)>;

		MaterialLibrary(Swim::Render::GpuMaterialTable& table, std::shared_ptr<const Swim::Render::MaterialTemplate> materialTemplate,
			Swim::Render::AssetResidencyService& residency, std::uint32_t samplerIndex, std::uint32_t pointSamplerIndex,
			std::uint32_t pixelArtMinifiedSamplerIndex = 0, std::uint32_t atlasSamplerIndex = 0);

		~MaterialLibrary();

		// The router is called for every existing and future set (and again on changes).
		void SetRouter(Router router);

		// Maps a material's texture handle to the asset to sample (MeshLibrary::Resolve, so a
		// texture registered again under its name never leaves materials on the fallback).
		using TextureResolver =
			std::function<Swim::Assets::AssetHandle<Swim::Assets::TextureAsset>(Swim::Assets::AssetHandle<Swim::Assets::TextureAsset>)>;

		// generation: changes whenever the resolver's answers may have (without it the
		// materials are rechecked in turn every frame).
		void SetTextureResolver(TextureResolver resolver, std::function<std::uint64_t()> generation = {})
		{
			textureResolver = std::move(resolver);
			resolverGeneration = std::move(generation);
		}

		// What a live view shows (bindless indices; Texture 0: no picture yet), and a number that
		// changes whenever an answer may have.
		struct ViewTexture
		{
			std::uint32_t Texture = 0;
			std::uint32_t Sampler = 0;
		};

		void SetViewResolver(std::function<ViewTexture(LiveViewHandle)> resolver, std::function<std::uint64_t()> generation)
		{
			viewResolver = std::move(resolver);
			viewGeneration = std::move(generation);
		}

		// Returns the material set index (the GPU Scene's MaterialSet). When the material table
		// has no free row, returns GetDefault() instead and logs one warning per library
		// (GetExhaustedCount counts them). Release ignores the default; a caller that Updates
		// the set it got should compare it with GetDefault() first, or it restyles the default.
		// Throws only when the default itself (the first Create) cannot be created.
		std::uint32_t Create(const MaterialDesc& desc);

		// The set named desc.Name when one exists (scenes re-run Init on reload), else Create.
		std::uint32_t GetOrCreate(const MaterialDesc& desc);

		bool Update(std::uint32_t materialSet, const MaterialDesc& desc);

		bool Release(std::uint32_t materialSet);

		const MaterialDesc* Find(std::uint32_t materialSet) const;

		// The set created with this name (0, the fallback row, when none).
		std::uint32_t FindByName(std::string_view name) const;

		std::uint32_t GetDefault() const { return defaultSet; }

		// Bindless sampler indices materials use (repeat addressing, linear or point filtered).
		std::uint32_t GetSamplerIndex(bool pointSampled) const { return pointSampled ? pointSampler : sampler; }

		// The packed MaterialSampler of a pixel-art material (StandardPbr::FlagPixelArt), for
		// feature shaders that sample with PixelArtSample: point index low, minification high.
		std::uint32_t GetPixelArtSamplers() const { return pointSampler | (pixelArtMinifiedSampler << 16); }

		std::uint32_t GetCount() const { return static_cast<std::uint32_t>(entries.size()); }

		// Material rows the table holds in total (the fallback row included); Create returns
		// the default once GetCount() plus retiring rows reach it.
		std::uint32_t GetCapacity() const;

		// Create calls that returned the default because the table was full.
		std::uint64_t GetExhaustedCount() const { return exhausted; }

		// Resolves textures that became resident since the last call.
		void Update();

		// See the class comment. Ending staging applies what was staged.
		void SetStaging(bool staging);

		bool IsStaging() const { return staging; }

		static Swim::Render::StandardPbr::Parameters ToParameters(const MaterialDesc& desc);

	  private:

		struct Entry
		{
			MaterialDesc Desc;
			std::shared_ptr<Swim::Render::MaterialInstance> Instance;
			Swim::Render::GpuMaterialHandle Handle;
			std::array<std::uint32_t, 5> TextureIndices{};
			bool Waiting = true; // A texture is not resident yet (it reads the fallback).
		};

		void Write(Entry& entry, bool force);

		void Route(std::uint32_t materialSet, const MaterialDesc& desc);

		void ApplyStaged();

		Swim::Render::GpuMaterialTable& table;
		std::shared_ptr<const Swim::Render::MaterialTemplate> materialTemplate;
		Swim::Render::AssetResidencyService& residency;
		std::uint32_t sampler = 0;
		std::uint32_t pointSampler = 0;
		std::uint32_t atlasSampler = 0; // None: the usual one.
		std::uint32_t pixelArtMinifiedSampler = 0;
		Router router;
		TextureResolver textureResolver;
		std::function<ViewTexture(LiveViewHandle)> viewResolver;
		std::function<std::uint64_t()> viewGeneration;
		std::uint64_t viewsSeen = 0;
		std::unordered_map<std::uint32_t, Entry> entries;
		std::uint32_t updates = 0; // Update calls, for the rotating recheck.
		std::uint64_t releasesSeen = 0;
		std::uint64_t generationSeen = 0;
		std::function<std::uint64_t()> resolverGeneration;
		std::uint64_t resolvedSeen = ~0ull;
		std::uint32_t rotationLeft = 16; // Frames of the rotating recheck left since the textures last changed.
		std::uint32_t defaultSet = 0;
		std::uint64_t exhausted = 0;
		bool staging = false;
		std::vector<std::uint32_t> stagedWrites;  // Sets whose instance is written when staging ends.
		std::vector<std::uint32_t> stagedRoutes;  // Sets routed when staging ends.
		std::vector<Swim::Render::GpuMaterialHandle> stagedReleases;
	};

} // namespace Engine
