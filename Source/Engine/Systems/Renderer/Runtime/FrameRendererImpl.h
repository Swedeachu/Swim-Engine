#pragma once
#include <mutex>

// FrameRenderer's private state, shared by the FrameRenderer*.cpp files.

#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"

#include "Engine/Systems/Renderer/ClusteredLighting/ClusteredLightAssigner.h"
#include "Engine/Systems/Renderer/Environment/EnvironmentBindings.h"
#include "Engine/Systems/Renderer/Environment/EnvironmentBuilder.h"
#include "Engine/Systems/Renderer/Features/ScreenLooks.h"
#include "Engine/Systems/Renderer/ForwardPlus/ForwardPlusRenderer.h"
#include "Engine/Systems/Renderer/Geometry/GeometryHeap.h"
#include "Engine/Systems/Renderer/GpuMaterials/GpuMaterialTable.h"
#include "Engine/Systems/Renderer/GpuScene/GpuScene.h"
#include "Engine/Systems/Renderer/Lights/GpuLightBuffer.h"
#include "Engine/Systems/Renderer/Materials/StandardMaterial.h"
#include "Engine/Systems/Renderer/Particles/ParticleSystem.h"
#include "Engine/Systems/Renderer/PostProcess/PostProcessor.h"
#include "Engine/Systems/Renderer/Reflections/PlanarReflectionRenderer.h"
#include "Engine/Systems/Renderer/Reflections/PlanarReflections.h"
#include "Engine/Systems/Renderer/Reflections/ReflectionProbeRenderer.h"
#include "Engine/Systems/Renderer/Reflections/ReflectionProbes.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphTransfers.h"
#include "Engine/Systems/Renderer/Residency/AssetResidencyService.h"
#include "Engine/Systems/Renderer/Residency/TextureResidency.h"
#include "Engine/Systems/Renderer/Resources/BindlessResourceTable.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/PathTracing/RtScene.h"
#include "Engine/Systems/Renderer/Runtime/LiveViews.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MotionBlur.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Renderer/Runtime/SceneViewports.h"
#include "Engine/Systems/Renderer/Runtime/ShaderLibrary.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceEffects.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceReference.h"
#include "Engine/Systems/Renderer/Shadows/ShadowAtlasAllocator.h"
#include "Engine/Systems/Renderer/Shadows/ShadowBindings.h"
#include "Engine/Systems/Renderer/Shadows/ShadowRenderer.h"
#include "Engine/Systems/Renderer/Skinning/SkinningSystem.h"
#include "Engine/Systems/Renderer/Temporal/TemporalAntiAliasing.h"
#include "Engine/Systems/Renderer/UiRendering/UiAtlasTextures.h"
#include "Engine/Systems/Renderer/UiRendering/UiRenderer.h"
#include "Engine/Systems/Renderer/Visibility/DepthConvention.h"
#include "Engine/Systems/Renderer/Visibility/GpuVisibility.h"
#include "Engine/Systems/Renderer/Visibility/HzbBuilder.h"
#include "Engine/Systems/Renderer/Visibility/RenderViewDesc.h"
#include "Engine/Systems/Renderer/Visibility/VisibilityDraws.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>
#include <future>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

namespace Engine
{

	namespace S = Swim::Rhi;
	namespace R = Swim::Render;

	namespace FrameRendererDetail
	{

		using S::ResourceState;

		// SkyBackground.slang's push constants (128 bytes).
		struct SkyConstants
		{
			float RayRight[4];
			float RayUp[4];
			float RayForward[4];
			float Zenith[4];
			float Horizon[4];
			float Ground[4];
			float SunDirection[4];
			float SunColor[4];
		};

		static_assert(sizeof(SkyConstants) == 128);

		// Draws source (the display-referred frame) into target, decoding sRGB for an sRGB target.
		// With rect: scaled into that rectangle of target, the rest cleared to black.
		void AddPresentPass(R::RenderGraph& graph, R::GraphTexture source, R::GraphTexture target, S::GraphicsPipeline& pipelineRef,
			S::PipelineLayout& layoutRef, S::Sampler& samplerRef, bool srgb, std::uint32_t width, std::uint32_t height,
			const PixelRect* rect = nullptr);

		// FXAA or the morphological edges/weights/blend chain, then sharpening, on the
		// display-referred frame (RGBA8 sRGB-encoded, ScreenAntiAliasing.slang).
		R::GraphTexture RecordScreenAntiAliasing(R::RenderGraph& graph, const RenderFeatureView& view, const RenderSettings& settings,
			R::GraphTexture color, R::GraphTexture depth, std::optional<R::GraphTexture> normal, RenderFeatureContext::Services services);

		// Half-size levels the screen blur (RenderSettings::Blur) uses for a frame height, 0 when
		// off; offset (optional) receives the tap offset in half texels.
		std::uint32_t ScreenBlurLevels(const RenderSettings& settings, std::uint32_t height, float* offset = nullptr);

		// The dual-filter blur chain over the display-referred frame (ScreenBlur.slang), mixed
		// back by strength everywhere or inside RenderSettings::Blur.Regions; color when off.
		R::GraphTexture RecordScreenBlur(R::RenderGraph& graph, const RenderFeatureView& view, const RenderSettings& settings,
			R::GraphTexture color, RenderFeatureContext::Services services);

		// RenderSettings::Effects, Grade and Fx are doing something this frame.
		bool ScreenEffectsActive(const RenderSettings& settings);

		// RenderSettings::Effects, Grade and Fx over the display-referred frame
		// (ScreenEffects.slang); color when every effect is off and the grade is neutral.
		R::GraphTexture RecordScreenEffects(R::RenderGraph& graph, const RenderFeatureView& view, const RenderSettings& settings,
			R::GraphTexture color, RenderFeatureContext::Services services);

		// Throws when a creation returned null; what names it in the message.
		template <typename Pointer> Pointer Require(Pointer pointer, const char* what)
		{
			if (!pointer)
			{
				throw std::runtime_error(std::string("FrameRenderer: cannot create the ") + what + " pipeline");
			}

			return pointer;
		}

		bool IsSrgbFormat(S::Format format);
		std::array<float, 3> Normalized(std::array<float, 3> v);
		bool SameSky(const R::Environment::ProceduralSky& a, const R::Environment::ProceduralSky& b);

		// A transient texture named prefix + name.
		R::GraphTexture CreateTarget(R::RenderGraph& graph, std::uint32_t width, std::uint32_t height, const char* prefix, S::Format format,
			S::TextureUsage usage, const char* name);

		// A complete set of Forward+ targets (the main view, probe faces, planar captures).
		R::ForwardPlusTargets CreateForwardTargets(
			R::RenderGraph& graph, std::uint32_t targetWidth, std::uint32_t targetHeight, const char* prefix);

		// The multisampled Forward+ targets the sky and opaque passes draw into (no back depth).
		R::ForwardPlusTargets CreateMsaaTargets(R::RenderGraph& graph, std::uint32_t targetWidth, std::uint32_t targetHeight,
			S::SampleCount samples, S::Format color = R::ForwardPlusRenderer::ColorFormat);

	} // namespace FrameRendererDetail

	struct FrameRenderer::Impl
	{
		Impl(RenderDevice& renderDevice, Swim::Assets::AssetSystem& assets, Swim::IO::AsyncIoService& io, Swim::Jobs::JobSystem* jobs,
			const FrameRendererDesc& desc);

		~Impl();

		// Construction, in order.
		void LoadComputePrograms();
		void CreateDrawPipelines();
		void CreateSharedResources();
		void CreateResidency(Swim::Assets::AssetSystem& assets, Swim::IO::AsyncIoService& io, Swim::Jobs::JobSystem* jobs);
		void CreateScenePasses();
		void CreateEffects();

		S::Device& device;
		RenderDevice& renderDevice;
		ShaderLibrary shaders;
		R::VisibilityDrawPath drawPath;
		FrameRendererDesc desc;

		// Programs.
		RuntimeComputeProgram visibilityProgram, clusterCull, clusterBounds, clusterAssign, clusterScan, sortProgram;
		RuntimeComputeProgram environmentSky, environmentDownsample, environmentPrefilter, environmentIrradiance, environmentLut;
		RuntimeComputeProgram environmentOverlay;			// Optional: feature overlays (clouds) in the environment.
		RuntimeComputeProgram probeResolve, probePrefilter; // Optional: reflection probes.
		RuntimeComputeProgram planarResolve;				// Optional: planar reflections.
		RuntimeComputeProgram postHistogram, postExposure, postBloomDown, postBloomUp, postComposite, postCompositeHdr;
		RuntimeComputeProgram temporalResolve, ssAo, ssBlur, ssComposite, ssReflection, ssReflectionTemporal, ssLinearDepth,
			ssCompositeHalf;
		RuntimeComputeProgram particleSimulate, particleEmit, particleCompact, particleFinalize, skinningProgram;
		RuntimeGraphicsProgram forwardBackDepth; // Optional (screen-space reflection thickness).
		std::unique_ptr<S::GraphicsPipeline> forwardBackDepthPipeline;
		// Optional: deferred local lights (RenderSettings::DeferredLocalLights).
		RuntimeGraphicsProgram forwardDeferred;
		std::unique_ptr<S::GraphicsPipeline> forwardDeferredPipeline;
		RuntimeComputeProgram forwardLocalLights;
		RuntimeGraphicsProgram forwardOpaque, forwardTransparent, forwardDepth, forwardPrepassed, shadowDepth, shadowMasked, particleRender,
			uiQuad, sceneViewport, skyBackground, present, postCompositeRaster;
		std::unique_ptr<S::GraphicsPipeline> forwardOpaquePipeline, forwardTransparentPipeline, forwardDepthPipeline,
			forwardPrepassedPipeline, shadowDepthPipeline, shadowMaskedPipeline;
		// Lean Forward+ pipelines (ForwardPlusRendererDesc::OpaqueLean): [0] colour and normal, [1] colour.
		std::array<std::unique_ptr<S::GraphicsPipeline>, 2> forwardOpaqueLeanPipelines, forwardPrepassedLeanPipelines;
		std::unique_ptr<S::GraphicsPipeline> forwardTransparentLeanPipeline;
		std::unique_ptr<S::GraphicsPipeline> particleAdditive, particleAlpha, uiPipeline, uiDepthPipeline, uiInvertPipeline,
			uiInvertDepthPipeline, skyPipeline, sceneViewportPipeline, sceneViewportTranslucentPipeline, sceneViewportOverlayPipeline,
			sceneViewportOverlayDepthPipeline, sceneOverlayPipeline;
		SceneOverlay overlay; // The main view's (SetOverlay).
		std::map<S::Format, std::unique_ptr<S::GraphicsPipeline>> presentPipelines;
		std::unique_ptr<S::GraphicsPipeline> postCompositeRasterPipeline; // RGBA8Unorm (FrameRenderer::Impl::directFrame).

		// Shared resources.
		std::unique_ptr<S::Texture> whiteTexture;
		std::unique_ptr<S::TextureView> whiteView;
		std::unique_ptr<S::Sampler> linearRepeat, atlasRepeat, pointRepeat, linearClamp, presentSampler, pixelArtMinified;
		std::unique_ptr<R::BindlessResourceTable> bindless;
		std::uint32_t materialSampler = 0;
		std::uint32_t pointMaterialSampler = 0;
		std::uint32_t atlasMaterialSampler = 0;
		std::uint32_t pixelArtMinifiedSampler = 0;
		bool whiteUploaded = false;
		std::optional<R::BindlessTextureHandle> glintTexture;
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> glintAsset;
		std::chrono::steady_clock::time_point glintEpoch = std::chrono::steady_clock::now();

		// Residency and scene.
		std::unique_ptr<R::GeometryHeap> geometry;
		std::unique_ptr<R::TextureResidency> textures;
		std::unique_ptr<R::AssetResidencyService> residency;
		std::shared_ptr<const R::MaterialTemplate> materialTemplate;
		std::unique_ptr<R::GpuMaterialTable> materialTable;
		std::unique_ptr<MaterialLibrary> materials;
		std::unique_ptr<MeshLibrary> meshes;
		std::unique_ptr<R::GpuScene> scene;
		std::unique_ptr<R::GpuLightBuffer> lights;
		std::unique_ptr<R::ParticleSystem> particles;
		std::unique_ptr<R::SkinningSystem> skinning;

		// Frame subsystems.
		std::unique_ptr<R::ForwardPlusRenderer> forward;
		std::unique_ptr<R::ShadowRenderer> shadows;
		std::unique_ptr<R::ClusteredLightAssigner> clusters;
		std::unique_ptr<R::EnvironmentBuilder> environmentBuilder;
		std::unique_ptr<R::ReflectionProbeRenderer> probeRenderer; // Null when its programs are missing.
		R::ReflectionProbes::Scheduler probeScheduler;
		// Probe slots whose faces changed and still need prefiltering (FiltersPerFrame a
		// frame), and the probe key each slot was last filtered for (a slot used before its
		// first filter for its current probe would show another probe's cube).
		std::vector<std::uint32_t> pendingFilters;
		std::vector<std::uint64_t> filteredKey;
		std::unique_ptr<R::PlanarReflectionRenderer> planarRenderer; // Null when its program is missing.
		R::PlanarReflections::Planner planarPlanner;
		std::unique_ptr<R::ScreenSpaceEffects> screenSpace;
		std::unique_ptr<R::TemporalAntiAliasing> temporal;
		SubframeAccumulator subframes;
		std::unique_ptr<R::PostProcessor> post;
		ScreenLooks looks; // RenderSettings::Looks (RecordPost).
		bool looksEnabled = true;
		std::unique_ptr<R::UiRenderer> ui;
		std::unique_ptr<R::UiAtlasTextures> atlasTextures;
		std::unique_ptr<SceneViewports> viewports;

		// Live views (FrameRendererLiveViews.cpp): scene cameras whose pictures materials and the
		// UI show. The visibility instances and the shadow atlas are made with the first picture.
		std::unique_ptr<LiveViews> liveViews;
		std::unique_ptr<R::GpuVisibility> liveVisibility;
		std::unique_ptr<R::GpuVisibility> liveShadowVisibility;
		std::unique_ptr<R::ShadowAtlasAllocator> liveAtlas;
		// This frame's graph: every picture something may sample (declared as reads), and what
		// RecordLiveView needs of the main view, taken when one is due.
		std::vector<R::GraphTexture> frameLiveTextures;

		struct LiveSource
		{
			R::ForwardPlusFrame Forward;
			R::ClusterGridDesc Grid;
		};

		std::optional<LiveSource> frameLiveSource;
		const Swim::Text::GlyphAtlas* attachedAtlas = nullptr;
		std::mutex atlasMutex; // FrameRenderer::GetGlyphAtlasMutex.
		// This frame's glyph atlas upload: made by the first UI pass, reused by the next (a
		// main viewport draws the world panels and the screen UI in two passes).
		R::UiAtlasFrame uiAtlasFrame;

		// Visibility instances (rebuilt when the page-slot count changes).
		std::unique_ptr<R::GpuVisibility> visibility;
		std::unique_ptr<R::GpuVisibility> shadowVisibility;
		std::unique_ptr<R::GpuVisibility> probeVisibility;	// Reflection probe capture views (own LOD history).
		std::unique_ptr<R::GpuVisibility> planarVisibility; // Planar reflection captures (own LOD history).
		std::unique_ptr<R::GpuVisibility> portalVisibility; // Views through portals.
		std::unique_ptr<R::GpuVisibility> transparentVisibility; // The main view's transparent bin under occlusion.
		RenderPortalFrame portals;
		bool portalsFailed = false; // Their program failed: logged once, not drawn again.
		std::uint32_t visibilitySlots = 0;
		std::map<std::uint32_t, R::StandardPbr::Parameters> routes; // Material set -> parameters.

		// Shadows.
		std::unique_ptr<R::ShadowAtlasAllocator> atlas;
		std::uint32_t atlasSize = 0;
		std::uint32_t atlasMinTile = 0;
		// The cascade cache (RenderSettings::ShadowCascadeCache): a persistent atlas and, per
		// (slot, cascade), the view last drawn into its tile.
		RuntimeGraphicsProgram shadowClear;
		std::unique_ptr<S::GraphicsPipeline> shadowClearPipeline;
		RuntimeGraphicsProgram shadowRestore;
		std::unique_ptr<S::GraphicsPipeline> shadowRestorePipeline;
		std::unique_ptr<S::Texture> shadowAtlasTexture;
		bool shadowAtlasWritten = false;
		// The static layer (RenderSettings::ShadowStaticLayer) and what its depth was drawn from:
		// the GPU Scene's static generation and the static external draws' generations.
		std::unique_ptr<S::Texture> shadowStaticTexture;
		bool shadowStaticWritten = false;
		std::uint64_t shadowStaticScene = 0;
		std::uint64_t shadowStaticExternal = 0;
		bool shadowStaticDirty = true;
		bool shadowDynamicExternal = true; // Last frame had shadow draws outside the static layer with no ShadowBounds.
		std::vector<R::GpuSceneBox> shadowExternalBoxes; // Last frame's ShadowBounds of moving feature casters.
		// Views PlanShadowCache left for FinishShadowRects: due cached cascades whose rect waits
		// for this frame's feature bounds (and the rect of everything else that changed).
		std::vector<std::pair<std::size_t, std::optional<R::ShadowRect>>> shadowPendingRects;

		struct CachedShadowView
		{
			R::GpuShadowView View;
			float CascadeFar = 0.0f;
			std::uint64_t Frame = 0;
			std::array<float, 3> CameraPosition{};
			std::array<float, 3> CameraForward{};
			std::array<float, 3> LightDirection{};
			R::ShadowTile Tile;
		};

		std::map<std::pair<std::uint32_t, std::uint32_t>, CachedShadowView> shadowCache;
		// The temporal reflection filter's history (ReflectionSettings::Temporal): written and
		// read in turn; invalid after a cut, a resize or a frame without the filter.
		std::array<std::unique_ptr<S::Texture>, 2> reflectionHistory;
		std::uint32_t reflectionHistoryLatest = 0;
		// Screen-space reflections of reflections: last frame's finished screen-space colour
		// (before TAA), read at reflective hits. TAA's own history accumulates many frames, so
		// reading it at a hit showed a moving object's trail - and every bounce between chrome
		// balls added another, older copy.
		std::array<std::unique_ptr<S::Texture>, 2> ssrColorHistory;
		std::uint32_t ssrColorLatest = 0;
		bool ssrColorValid = false;
		bool reflectionHistoryValid = false;
		std::uint64_t shadowFrames = 0;
		std::uint64_t lastShadowFrame = 0;

		// The cascade cache: cascade 0 is drawn every frame, cascade 1 every second frame and
		// the others every fourth (staggered). A cascade is redrawn sooner when its tile moved,
		// the light turned, or the camera moved or turned enough to shift the cascade's slice by
		// a few percent of its radius. A cascade kept this frame keeps the view (and split
		// distance) its depth was drawn with, so lookups stay consistent; moving casters in far
		// cascades lag by at most three frames. Spot and point views are drawn every frame.
		// With the static layer a due cascade keeps its view and redraws only its dynamic
		// casters; the static layer is redrawn when the view moves or static content changed.
		// Returns the imported persistent atlas and fills shadowFrame's Atlas and Render (and
		// StaticAtlas and StaticRender).
		R::GraphTexture PlanShadowCache(R::RenderGraph& graph, R::ShadowPlan& plan, R::ShadowFrame& shadowFrame, const RenderCamera& camera,
			std::span<const R::ShadowCasterDesc> casters, const RenderSettings& settings);

		// (Re)creates the cached atlas and the static layer's for an atlas of this size.
		void EnsureShadowAtlases(std::uint32_t size, bool staticLayer);

		// After the features prepared their shadow draws: a change in the static external draws
		// redraws the static layer next frame.
		void NoteStaticShadowDraws(std::span<const R::ExternalGeometryDraws> draws);
		// After the features' geometry: widens the pending cascades' redraw rects over this
		// frame's feature shadow bounds (or the whole tile when one is unknown).
		void FinishShadowRects(const R::ShadowPlan& plan, R::ShadowFrame& shadowFrame, std::span<const R::ExternalGeometryDraws> draws);

		// Environment (persistent, rebuilt when the sky changes).
		std::unique_ptr<S::Texture> prefiltered;
		std::unique_ptr<S::Buffer> irradiance;
		std::unique_ptr<S::Texture> brdfLut;
		R::EnvironmentMapDesc environmentMap;
		std::optional<R::Environment::ProceduralSky> builtSky;
		bool lutBuilt = false;
		bool environmentValid = false;
		bool environmentHadFeatures = false;  // The last build included feature overlays.
		double environmentBuiltTime = -1.0e9; // featureTime of the last build.
		std::unordered_set<const RenderFeature*> environmentFeatureFailures;
		std::vector<const RenderFeature*> removedFeatures; // Since the last extraction.
		// The latest glint, sky cube map and overlay set while a frame renders, applied when it
		// finishes (SetRenderInFlight(false)); stagedSkyOn is what HasSkyCubemap answers meanwhile.
		std::function<void()> stagedGlint, stagedSky, stagedOverlay;
		std::optional<bool> stagedSkyOn;

		// What the frame reads from the mesh and material libraries, taken at extraction (the
		// owner thread may change the libraries while a pipelined frame renders).
		void ExtractLibraries();
		std::vector<MeshLibrary::PageSlot> framePageSlots;
		std::uint32_t frameMaterials = 0;
		std::uint32_t frameRequestedMeshes = 0;
		std::uint32_t frameRequestedTextures = 0;
		std::uint64_t libraryExtractions = 0;
		static constexpr std::uint32_t LutSize = 128;
		static constexpr std::uint32_t LutSamples = 256;

		// History.
		std::optional<std::array<float, 16>> previousViewProjection;

		// RenderSettings::Lighting = PathTraced (FrameRendererPathTracing.cpp).
		struct PathTracingState
		{
			std::unique_ptr<R::RtScene> Scene;
			std::unique_ptr<RuntimeComputeProgram> Import;
			std::unique_ptr<RuntimeComputeProgram> Trace;
			std::unique_ptr<RuntimeComputeProgram> Accumulate;
			std::unique_ptr<RuntimeComputeProgram> Detail;
			std::unique_ptr<RuntimeComputeProgram> DetailApply;
			std::array<std::unique_ptr<S::Texture>, 2> History;	 // Accumulated radiance, ping-pong.
			std::array<std::unique_ptr<S::Texture>, 2> Surfaces; // First-hit normal and distance, ping-pong.
			std::array<std::unique_ptr<S::Buffer>, 2> Reservoirs; // Local-light reservoirs, ping-pong.
			std::array<bool, 2> Initialized{};
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			std::uint32_t Current = 0;
			bool HistoryValid = false;
			std::uint32_t Frame = 0;
			std::optional<std::array<float, 16>> PreviousViewProjection;
			std::optional<std::array<float, 3>> PreviousCamera;
			std::vector<std::uint64_t> LightOwners; // The last frame's local lights, row by row.
			std::string Error; // Set once path tracing failed; it stays off.
			// This frame's ray reconstruction guides (the upscale pass reads them); Graph is the
			// graph they belong to, so a stale set is never used.
			struct Guides
			{
				std::uint64_t Graph = 0;
				R::GraphTexture DiffuseAlbedo;
				R::GraphTexture SpecularAlbedo;
				R::GraphTexture NormalRoughness;
				R::GraphTexture SpecularHitDistance;
				R::GraphTexture BeforeTransparency;
			};
			std::optional<Guides> FrameGuides;
			// This frame's scene for the texel detail pass after the upscaler.
			struct DetailScene
			{
				std::uint64_t Graph = 0;
				const S::AccelerationStructure* Tlas = nullptr;
				const S::Buffer* Records = nullptr;
				std::uint64_t RecordBytes = 0;
				R::GraphPass BuildPass{};
				R::GraphBuffer Vertices{};
				R::GraphBuffer Indices{};
				R::GraphBuffer Palette{};
				R::GraphTexture Voxel{};
				S::Format VoxelFormat = S::Format::RGBA8Unorm;
				std::uint32_t VoxelLayers = 1;
				std::array<float, 16> InverseViewProjection{};
				std::array<float, 4> Camera{};
				float Strength = 1.0f;
				float Magnify = 1.0f; // How much narrower than about 70 degrees the view is (zoom).
			};
			std::optional<DetailScene> FrameDetail;
		};

		PathTracingState pathTracing;
		bool historyBroken = false; // A frame failed: the next starts like a camera cut.
		ViewportSizer viewportSizer; // The scene's size under a main viewport.
		std::optional<RenderCamera> lastValidCamera;
		bool cameraRejected = false; // The latest camera was unusable (logged once per run of them).
		std::uint64_t frameIndex = 0;
		// Stats only: a scan of every mesh, every 32 extractions while assets are pending or the
		// requests changed, otherwise every 1024.
		std::uint32_t residentMeshes = 0;
		std::array<std::uint32_t, 2> countedRequests{};
		std::uint32_t residentTextures = 0;
		double featureTime = 0.0;
		std::unordered_map<std::string, std::unique_ptr<RuntimeComputeProgram>> featurePrograms; // Loaded on first use.
		// Feature geometry programs: space 0 is the pass's frame schema (the union of the
		// engine programs' own), space 1 the shared bindless space.
		std::array<S::DescriptorSchemaDesc, 2> geometryForwardSpaces;
		std::array<S::DescriptorSchemaDesc, 2> geometryShadowSpaces;
		// Feature draws may record on several threads at once (RenderSettings::RecordingLists).
		std::mutex geometryMutex;
		std::map<std::pair<std::string, bool>, std::unique_ptr<RuntimeGraphicsProgram>> geometryPrograms; // (name, shadow).
		// (name, pass, prepassed, cull, samples, alpha to coverage, depth bias, slope depth bias, outputs).
		std::map<std::tuple<std::string, std::uint32_t, bool, std::uint32_t, std::uint32_t, bool, float, float, std::uint32_t>,
			std::unique_ptr<S::GraphicsPipeline>>
			geometryPipelines;
		// Pipelines being made on a worker for deferred draws (same keys), and how many each
		// program has pending: its deferred draws all skip until none is (the depth prepass and
		// opaque draws of one feature stay in step). Declared after the programs and pipelines,
		// so destruction waits for the workers before those go.
		std::map<decltype(geometryPipelines)::key_type, std::future<std::unique_ptr<S::GraphicsPipeline>>> pendingPipelines;
		std::unordered_map<std::string, std::uint32_t> pendingPipelineCounts;
		// Multisampled scene geometry (RenderSettings::MsaaSamples), per sample count: the sky,
		// depth prepass and opaque pipelines and a Forward+ renderer drawing with them. Made on
		// first use and kept (three counts at most) until the renderer goes, so a frame in
		// flight never loses its pipelines when the setting changes.
		struct MsaaPasses
		{
			std::unique_ptr<S::GraphicsPipeline> Sky, Depth, Opaque, Prepassed;
			std::array<std::unique_ptr<S::GraphicsPipeline>, 2> OpaqueLean, PrepassedLean;
			std::unique_ptr<R::ForwardPlusRenderer> Forward;
			// ForwardPlusOutputs::CompactColor targets (RenderSettings::CompactMultisampledColor).
			std::unique_ptr<S::GraphicsPipeline> SkyCompact, OpaqueCompact, PrepassedCompact;
			std::unique_ptr<R::ForwardPlusRenderer> ForwardCompact;
		};

		std::map<std::uint32_t, MsaaPasses> msaaPasses;
		std::map<std::uint32_t, std::unique_ptr<S::GraphicsPipeline>> msaaSkyCube; // SkyCubemap per sample count.
		// FrameRenderer::SetSkyCubemap: the faces (kept for a re-upload after an abandoned
		// frame), the cube, and its program and pipelines (made with the first cube map).
		std::vector<std::byte> skyCubeFaces;
		std::uint32_t skyCubeSize = 0;
		std::unique_ptr<S::Texture> skyCube;
		bool skyCubeUploaded = false;
		bool skyCubeFailed = false; // The program or a pipeline could not be made (logged once).
		std::uint64_t skyCubeImportFrame = ~0ull;
		const R::RenderGraph* skyCubeImportGraph = nullptr;
		std::optional<R::GraphTexture> skyCubeImport;
		RuntimeGraphicsProgram skyCubeProgram;
		std::unique_ptr<S::GraphicsPipeline> skyCubePipeline;

		// The cube in this graph, uploaded first when new (one import per graph).
		R::GraphTexture ImportSkyCube(R::RenderGraph& graph);

		// The SkyCubemap pipeline for a sample count; null when unavailable.
		S::GraphicsPipeline* SkyCubePipeline(S::SampleCount samples, S::Format color);
		std::set<std::uint32_t> msaaFailed;					 // Counts whose pipelines could not be made (logged once).
		RuntimeGraphicsProgram forwardDepthCoverage; // Loaded with the first multisampled frame.
		// The resolve per ForwardPlusOutputs (All, ColorAndNormal, Color): it reads and writes only
		// the targets the frame keeps.
		std::array<RuntimeGraphicsProgram, 3> msaaResolve;
		std::array<std::unique_ptr<S::GraphicsPipeline>, 3> msaaResolvePipelines;


		// Upscaling and frame generation (RenderSettings::Upscaling, FrameGeneration, LowLatency)
		// through the device's upscaler; FrameRendererUpscale.cpp.
		struct UpscalePlan
		{
			S::Upscaler* Upscaler = nullptr;
			bool Active = false;		  // The upscaler resolves the frame in place of TAA.
			bool FrameGeneration = false; // Its inputs are tagged this frame.
			float FrameGenerationResting = 0.0f; // The refresh rate the game already renders at (frame generation rests).
			S::UpscalerQuality Quality = S::UpscalerQuality::Quality;
			std::uint32_t OutputWidth = 0; // The scene's size; the frame renders at Width x Height.
			std::uint32_t OutputHeight = 0;
			std::uint32_t RenderWidth = 0;
			std::uint32_t RenderHeight = 0;
			bool Reset = false;
		};

		// Picks this frame's render size and applies the latency and frame generation modes;
		// adjusts settings (the frame's copy) for an upscaled frame.
		UpscalePlan PlanUpscale(RenderSettings& settings, const RenderFrameInput& input, const RenderStats& stats, std::uint32_t width,
			std::uint32_t height, bool viewport, bool draw3D);

		// UpscalingMode::Auto: whether upscaling saves more GPU time than its own pass costs.
		bool AutoUpscale(const RenderStats& stats, double pixelRatio, std::uint32_t width, std::uint32_t height);

		void SetUpscaleConstants(const UpscalePlan& plan, const RenderFrameInput& input, const std::array<float, 16>& viewProjection,
			const std::array<float, 2>& jitterPixels, bool cut);

		// The upscaler's pass: render-size colour, depth and velocity to an output-size colour.
		R::GraphTexture RecordUpscale(R::RenderGraph& graph, const UpscalePlan& plan, R::GraphTexture color,
			const R::ForwardPlusTargets& targets, const RenderCamera& camera);

		// Output-size depth, object id, velocity and normal for the passes after the upscaler.
		R::ForwardPlusTargets RecordUpscaleGuides(R::RenderGraph& graph, const UpscalePlan& plan, const R::ForwardPlusTargets& targets);

		// A copy of the frame before its UI (frame generation's hudless input).
		R::GraphTexture RecordHudless(R::RenderGraph& graph, R::GraphTexture frame, std::uint32_t width, std::uint32_t height);

		// The UI layer from the frames before and after the UI, and the frame generation tags.
		void RecordFrameGenerationInputs(R::RenderGraph& graph, const UpscalePlan& plan, const R::ForwardPlusTargets& targets,
			R::GraphTexture hudless, R::GraphTexture final, std::uint32_t width, std::uint32_t height);

		bool LoadUpscalePrograms();

		RuntimeGraphicsProgram upscaleGuides;
		std::unique_ptr<S::GraphicsPipeline> upscaleGuidesPipeline;
		RuntimeGraphicsProgram upscaleUi;
		std::unique_ptr<S::GraphicsPipeline> upscaleUiPipeline;
		bool upscaleFailed = false; // The programs are missing or the pipelines failed (logged once).
		std::array<std::uint32_t, 2> upscaleRenderSize{};
		bool upscaleWasActive = false;
		bool autoUpscaleOn = true;
		std::uint64_t autoUpscaleSample = 0;
		std::uint32_t autoUpscaleHold = 0;
		double upscalePassMilliseconds = 0.0;
		std::string upscaleStatusLogged;
		std::string upscaleFrameLogged;		 // Debug level 2: the last upscale summary written.
		std::string frameGenerationErrorLogged;
		// The rendered frame rate, for resting frame generation at the display's refresh rate.
		std::chrono::steady_clock::time_point renderedFrameLast{};
		std::chrono::steady_clock::time_point frameGenerationSwitched{};
		double renderedFrameSeconds = 0.0;
		bool frameGenerationResting = false;

		// The sample count a frame's scene geometry uses: the setting, lowered to the device's
		// limit, or one sample when the multisampled passes are unavailable.
		S::SampleCount MsaaSampleCount(const RenderSettings& settings);

		// Resolves the multisampled opaque targets into the single-sample ones (ForwardMsaaResolve.slang).
		void RecordMsaaResolve(R::RenderGraph& graph, const R::ForwardPlusTargets& source, const R::ForwardPlusTargets& target,
			std::uint32_t width, std::uint32_t height);
		RuntimeComputeProgram hzbProgram; // Loaded with the first feature that uses occlusion.
		std::unique_ptr<R::HzbBuilder> hzbBuilder;
		std::unique_ptr<R::HzbBuilder> sceneHzbBuilder; // The main view's two-phase occlusion.
		R::HzbBuilder& SceneHzbBuilder();

		struct PendingProgram
		{
			RuntimeShaderDesc Desc;
			std::function<void(std::string_view)> Done;
		};

		std::vector<PendingProgram> pendingPrograms; // ReplaceProgram, applied by ApplyPrograms.

		// Replaced programs, destroyed once the last frame that could use them completed.
		struct RetiredPrograms
		{
			S::TimelinePoint After;
			std::vector<std::unique_ptr<RuntimeComputeProgram>> Compute;
			std::vector<std::unique_ptr<RuntimeGraphicsProgram>> Graphics;
			std::vector<std::unique_ptr<S::GraphicsPipeline>> Pipelines;
		};

		std::vector<RetiredPrograms> retiredPrograms;

		void CollectPrograms();
		std::function<void(std::string_view, const RuntimeComputeProgram&, std::span<std::byte>)> overrideConstants;

		RenderFeatureGeometryPipeline GetGeometryPipeline(std::string_view name, RenderGeometryPass pass, bool prepassed,
			const RenderGeometryState& state, S::SampleCount samples, R::ForwardPlusOutputs outputs, bool defer);
		// Marks a view's feature draws as redrawn every frame (RenderSettings::DeferFeaturePipelines).
		void DeferredDraws(std::vector<R::ExternalGeometryDraws>& draws, const RenderSettings& settings) const;
		// Waits for every pipeline being made on a worker and keeps them (before programs change).
		void FinishPendingPipelines();

		std::unique_ptr<S::GraphicsPipeline> CreateGeometryPipeline(std::string_view name, const RuntimeGraphicsProgram& program,
			RenderGeometryPass pass, bool prepassed, S::CullMode cull, S::SampleCount samples, bool alphaToCoverage, float depthBias,
			float slopeBias, R::ForwardPlusOutputs outputs);

		// Before recording a frame; after is the last submission (the old programs' last use).
		void ApplyPrograms(S::TimelinePoint after);

		RenderFeatureContext::Services FeatureServices();

		// The frame state the scene passes (shadows, visibility, Forward+) record from.
		struct SceneInputs
		{
			R::RenderGraph& Graph;
			const RenderSettings& Settings;
			const RenderFrameInput& Input;
			RenderStats& Stats;
			std::span<const std::shared_ptr<RenderFeature>> Features;
			const RenderFeatureView& FeatureView;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			const std::array<float, 16>& ViewProjection;
			const std::array<float, 2>& Jitter;
			const Engine::GpuGlint& Glint;
			const R::RenderViewDesc& ViewDesc;
			const std::vector<R::ForwardPlusPageSlot>& ForwardSlots;
			const std::vector<R::ShadowPageSlot>& ShadowSlots;
			const std::vector<std::uint32_t>& IndexPages;
			const R::GeometryGraphResources& Geometry;
			const R::GpuMaterialGraphResources& Materials;
			const R::GpuSceneGraphResources& Scene;
			const R::GpuLightGraphResources& Lights;
			const std::optional<R::EnvironmentGraphResources>& Environment;
			const std::optional<R::GraphTexture>& Lut;
			const R::ForwardPlusTargets& Targets;
			bool Draw3D = false;
			bool Temporal = false;
			// Multisampled frames: the targets the sky and opaque passes draw into, resolved into Targets.
			const R::ForwardPlusTargets* MsaaTargets = nullptr;
			const UpscalePlan* Upscale = nullptr;
		};

		// Draws the features add to the geometry passes; prepared once per frame, after the shadow plan.
		struct FeatureGeometry
		{
			std::vector<R::ExternalGeometryDraws> Draws;
			std::vector<RenderFeatureShadowView> ShadowViews;
			bool Prepared = false;
		};

		// What the scene passes produced; the Forward+ frame points into it.
		struct ScenePasses
		{
			std::optional<R::ShadowGraphResources> Shadows;
			std::optional<R::VisibilityGraphResources> Visible; // Single, or the early phase with occlusion.
			// Two-phase occlusion (RenderSettings::Occlusion): the HZB of the early depth, the late
			// phase tested against it, and the transparent bin's own Single cull.
			std::optional<R::HzbGraphResources> SceneHzb;
			std::optional<R::VisibilityGraphResources> LateVisible;
			std::optional<R::VisibilityGraphResources> TransparentVisible;
			bool TwoPhase = false;
			bool EngineTransparent = true; // Some material blends (RecordVisibility).
			R::ClusterGridDesc Grid;
			std::optional<R::ClusterGraphResources> Clusters;
			R::ForwardPlusFrame Forward;
		};

		struct EnvironmentInputs
		{
			R::RenderGraph& Graph;
			const RenderSettings& Settings;
			const RenderFeatureView& FeatureView;
			std::span<const std::shared_ptr<RenderFeature>> Features;
			bool Draw3D = false;
		};

		struct EnvironmentOutputs
		{
			std::optional<R::EnvironmentGraphResources>& Environment;
			std::optional<R::GraphTexture>& Lut;
			bool& Rebuilt;
			bool& WithFeatures;
		};

		// The BRDF LUT and the environment maps (rebuilt when the sky or its feature overlays change).
		void RecordEnvironment(const EnvironmentInputs& in, const EnvironmentOutputs& out);

		// screenView: the window, when it is not the scene's view.
		R::GraphTexture RunFeatures(const SceneInputs& in, RenderFeatureStage stage, R::GraphTexture color, const RenderFeatureView* screenView = nullptr);

		// in is the scene at its render size; display the frame after the upscaler (in itself
		// when nothing upscales), for every pass after the temporal resolve.
		R::GraphTexture RecordPost(const SceneInputs& in, const SceneInputs& display, R::GraphTexture sceneOutput,
			const std::optional<R::ParticleGraphResources>& particles);

		R::GraphTexture RecordPostDisplay(const SceneInputs& in, R::GraphTexture resolved);

		// Which UI items a RecordUi call draws: all, or with a main viewport the world panels
		// (on the scene) and then the screen overlays (on the window).
		enum class UiPass : std::uint8_t
		{
			All,
			World,
			Screen,
		};

		// Draws the UI over target by layer, with the screen blur between layers when
		// RenderSettings::Blur.AfterUiLayer asks for it; returns the final frame. windowView: the
		// view of a window-sized target (the screen pass with a main viewport).
		R::GraphTexture RecordUi(const SceneInputs& in, R::GraphTexture target, const S::TimelinePoint& lastCompletion, bool& atlasPending,
			bool& viewportsPending, UiPass pass = UiPass::All, const RenderFeatureView* windowView = nullptr);

		void PrepareFeatureGeometry(const SceneInputs& in, FeatureGeometry& geometry);

		void RecordShadows(const SceneInputs& in, FeatureGeometry& geometry, ScenePasses& out);

		void RecordVisibility(const SceneInputs& in, ScenePasses& out);

		// SceneInputs must outlive the frame's graph recording: the Forward+ hooks read it.
		std::optional<R::ForwardPlusGraphResources> RecordForward(const SceneInputs& in, const FeatureGeometry& geometry, ScenePasses& out);
		// Path tracing is asked for and the device and shader set can do it.
		bool PathTracingActive(const RenderSettings& settings) const;
		// Traces the opaque scene and writes it over the scene colour (after the opaque pass).
		void RecordPathTracing(const SceneInputs& in, R::GraphTexture color, R::GraphTexture depth);
		// The upscaled colour with the voxel textures' output-size detail (RecordPathTracing's
		// FrameDetail of this graph; color itself without one).
		R::GraphTexture RecordTexelDetail(R::RenderGraph& graph, R::GraphTexture color, R::GraphTexture depth, std::uint32_t width, std::uint32_t height,
			std::uint32_t renderWidth);

		// Portals (FrameRendererPortals.cpp): the views through them, then their openings as
		// opaque draws of the main frame. Called once out.Forward describes the main view.
		struct PortalView;
		struct PortalPass;

		void RecordPortals(const SceneInputs& in, ScenePasses& out);

		R::ExternalGeometryDraws DrawPortals(
			PortalPass& pass, const PortalView& view, std::uint32_t viewWidth, std::uint32_t viewHeight);

		// The NDC rectangle (min, max) of an opening that `view` can see.
		std::optional<std::array<float, 4>> VisiblePortalBounds(const RenderPortal& portal, const PortalView& view) const;

		R::ForwardPlusTargets RecordPortalView(
			PortalPass& pass, const PortalView& parent, std::uint32_t entryIndex, const std::array<float, 4>& bounds);

		void ApplyCameraWarp();

		// Clears every Forward+ target; rayRight/rayUp are the view's right and up scaled by the
		// half-angle tangents.
		void RecordSky(R::RenderGraph& graph, const RenderSettings& settings, const R::ForwardPlusTargets& skyTargets,
			const std::array<float, 3>& rayRight, const std::array<float, 3>& rayUp, const std::array<float, 3>& rayForward,
			std::uint32_t skyWidth, std::uint32_t skyHeight, const char* passName = "Sky background", bool behindScene = false);

		// The view's right and up, scaled by the half-angle tangents (the sky's ray basis).
		static std::pair<std::array<float, 3>, std::array<float, 3>> SkyRays(const RenderCamera& camera);

		// RenderViewDesc::LodScale for a view of this camera `height` pixels tall: pixels per
		// world unit at distance 1, from the projection's y scale (1 / tan(fovY / 2)).
		static float LodScale(const RenderCamera& camera, std::uint32_t height)
		{
			const float tanHalf = std::tan(camera.VerticalFov * 0.5f);
			const float yScale = camera.Projection[5] != 0.0f ? std::abs(camera.Projection[5]) : tanHalf > 0.0f ? 1.0f / tanHalf : 1.0f;
			return std::isfinite(yScale) && yScale > 0.0f ? yScale * float(height) * 0.5f : 1.0f;
		}

		// The colour the targets clear to when the sky is drawn behind the scene (RecordSky
		// with behindScene): the sky-off colour when there is no sky to draw, else zero.
		std::optional<std::array<float, 4>> SkyClearOnly(const RenderSettings& settings);

		// The main view's frame state the reflection captures render from.
		struct CaptureInputs
		{
			R::RenderGraph& Graph;
			const RenderSettings& Settings;
			const RenderFrameInput& Input;
			RenderStats& Stats;
			const std::vector<std::uint32_t>& IndexPages;
			const R::GeometryGraphResources& Geometry;
			const R::GpuSceneGraphResources& Scene;
			const R::GpuLightGraphResources& Lights;
			const std::optional<R::EnvironmentGraphResources>& Environment;
			const R::ForwardPlusTargets& Targets;
			const R::ClusterGridDesc& Grid;
			const R::ForwardPlusFrame& ForwardFrame;
		};

		void RecordReflectionProbes(const CaptureInputs& in, std::optional<R::ScreenSpaceFrame::ProbeInputs>& probeInputs);
		std::vector<R::GpuReflectionProbeRecord> ActiveProbeRecords(
			const R::ReflectionProbes::Plan& plan, std::span<const R::ReflectionProbeDesc> probes) const;
		void RecordProbeCapture(const CaptureInputs& in, const R::ReflectionProbes::FaceCapture& capture,
			const R::ReflectionProbeRenderer::Atlases& atlases, const std::optional<R::ReflectionCaptureProbes>& captureProbes);
		void RecordProbeFilters(R::RenderGraph& graph, const R::ReflectionProbes::Plan& plan,
			std::span<const R::ReflectionProbeDesc> probes, const R::ReflectionProbeRenderer::Atlases& atlases, std::size_t filtersPerFrame,
			std::uint32_t prefilterSamples);

		// Imports the live views' pictures, before anything that samples them.
		void ImportLiveViews(R::RenderGraph& graph);
		// Draws this frame's due live view: last in the graph, after everything that shows it.
		// True when it was recorded.
		bool RecordLiveView(const SceneInputs& in);
		void EnsureLiveVisibility();

		void RecordPlanarReflections(const CaptureInputs& in, std::uint32_t width, std::uint32_t height,
			const std::array<float, 16>& viewProjection, const std::optional<R::ScreenSpaceFrame::ProbeInputs>& probeInputs,
			std::optional<R::ScreenSpaceFrame::PlanarInputs>& planarInputs);

		struct ScreenSpaceInputs
		{
			R::RenderGraph& Graph;
			const RenderSettings& Settings;
			const RenderCamera& Camera;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			const std::array<float, 2>& Jitter;
			bool Temporal = false;
			bool Draw3D = false;
			const R::ForwardPlusTargets& Targets;
			const std::optional<R::ScreenSpaceFrame::ProbeInputs>& Probes;
			const std::optional<R::ScreenSpaceFrame::PlanarInputs>& Planar;
			// Nothing draws into the screen-space output after it is finished (no particles or
			// before-temporal features, and TAA resolves into its own texture): the reflection
			// colour history can be that output instead of a copy of it.
			bool OutputUntouched = false;
		};

		R::ScreenSpaceGraphResources RecordScreenSpace(const ScreenSpaceInputs& in);

		// The Forward+ targets something reads after the opaque and transparent passes this frame
		// (ForwardPlusTargets::Outputs): screen-space effects, reflections and debug views need
		// them all; temporal resolve, motion blur, render masks, editing looks and the crisp
		// screen anti-aliasing gate need velocity, object id and normal; otherwise colour alone.
		R::ForwardPlusOutputs ForwardOutputs(const RenderSettings& settings, const RenderFrameInput& input,
			std::span<const std::shared_ptr<RenderFeature>> features, bool draw3D, bool temporal) const;

		// Uploads and frame work a frame staged: aborted if recording throws, committed once submitted.
		struct FramePending
		{
			bool Residency = false;
			bool Materials = false;
			bool Scene = false;
			bool Lights = false;
			bool Particles = false;
			bool Skinning = false;
			bool Atlas = false;
			bool Viewports = false;
			bool LiveView = false;
		};

		void AbortFrame(const FramePending& pending);

		void CommitFrame(const FramePending& pending, const S::TimelinePoint& completion);

		// Times a frame's consecutive CPU phases, each from the end of the one before.
		struct CpuLaps
		{
			std::vector<RenderStats::PassTiming>& Phases;
			std::chrono::steady_clock::time_point Start;

			void operator()(const char* name)
			{
				const auto now = std::chrono::steady_clock::now();
				Phases.push_back({ name, std::chrono::duration<double, std::milli>(now - Start).count() });
				Start = now;
			}
		};

		struct FrameBuildInputs
		{
			R::RenderGraph& Graph;
			RenderDevice& Device;
			const RenderDevice::Frame& Frame;
			const RenderSettings& Settings;
			const RenderFrameInput& Input;
			RenderStats& Stats;
			std::span<const std::shared_ptr<RenderFeature>> Features;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			const std::array<float, 16>& ViewProjection;
			const std::array<float, 2>& Jitter;
			const Engine::GpuGlint& Glint;
			const S::TimelinePoint& LastCompletion;
			CpuLaps& Lap;
			bool LateAcquire = false;
			bool Cut = false;
			bool Temporal = false;
			// With a main viewport: Width x Height is the scene, drawn into this rect of the window.
			std::uint32_t WindowWidth = 0;
			std::uint32_t WindowHeight = 0;
			std::optional<PixelRect> Viewport;
			// FrameRenderer::Prewarm: record and compile only; the transients are reserved in every
			// frame slot's executor instead of executing (BuildAndExecute returns no completion).
			bool DryRun = false;
			const UpscalePlan* Upscale = nullptr;
		};

		struct FrameBuildOutputs
		{
			FramePending Pending;
			bool EnvironmentRebuilt = false;
			bool EnvironmentWithFeatures = false;
			std::optional<R::GraphReadback> Capture;
			std::optional<S::TimelinePoint> Submitted; // The executor submitted the frame.
			std::size_t Reserved = 0;				   // DryRun: transients created ahead.
		};

		// Builds, compiles and executes the frame's graph; the scene inputs it records from stay
		// alive until the executor has recorded every pass.
		S::TimelinePoint BuildAndExecute(const FrameBuildInputs& in, FrameBuildOutputs& out);

		// Shadows, visibility, Forward+ and the reflection captures of a frame with 3D draws.
		void RecordScene(const SceneInputs& in, FeatureGeometry& geometry, CpuLaps& lap,
			std::optional<R::ScreenSpaceFrame::ProbeInputs>& probeInputs, std::optional<R::ScreenSpaceFrame::PlanarInputs>& planarInputs);

		std::optional<R::ParticleGraphResources> SimulateParticles(const FrameBuildInputs& in, FramePending& pending);

		// The camera's bindless glint texture index (0 without one).
		std::uint32_t GlintIndex();

		void ResetHistories(bool cameraCut, bool temporalOn);

		// The late acquire after the frame is submitted, and the copy of the held frame into the
		// image; the device's completion (the copy's, or completion without an image).
		S::TimelinePoint AcquireAndCopy(RenderDevice& device, RenderDevice::Frame& frame, S::TimelinePoint completion, std::uint32_t width,
			std::uint32_t height, CpuLaps& lap);

		// The state a submitted frame leaves for the next one.
		void FinishFrame(const RenderSettings& settings, const FrameBuildOutputs& built, const std::array<float, 16>& viewProjection);

		// The frame's persistent GPU state, imported into the graph (skinning recorded as well).
		struct FrameImports
		{
			R::GpuResidencyGraphResources Residency;
			R::GpuMaterialGraphResources Materials;
			R::GpuSceneGraphResources Scene;
			R::GpuLightGraphResources Lights;
		};

		FrameImports ImportFrame(R::RenderGraph& graph, FramePending& pending, const RenderSettings& settings);

		// The view render features see this frame (advances the feature clock by the frame's delta).
		RenderFeatureView BuildFeatureView(const RenderFrameInput& input, const RenderSettings& settings,
			const std::array<float, 16>& viewProjection, const std::array<float, 2>& jitter, bool cut, bool temporal, std::uint32_t width,
			std::uint32_t height);

		void FillFrameStats(RenderStats& stats, std::uint32_t width, std::uint32_t height);

		void RecordPresentation(R::RenderGraph& graph, const RenderDevice::Frame& frame, bool lateAcquire, R::GraphTexture postOutput,
			std::uint32_t width, std::uint32_t height);
		// Set while a frame is built: the acquired image, imported, which the post composite
		// writes itself when nothing after it needs a frame target of its own (no present copy).
		// SWIM_DIRECT_FRAME=0 keeps the copy.
		std::optional<R::GraphTexture> directFrame;

		S::TimelinePoint PresentHeldFrame(const RenderDevice::Frame& frame, std::uint32_t width, std::uint32_t height);

		void ReturnImage(const RenderDevice::Frame& frame, std::uint32_t width, std::uint32_t height);

		void Route(std::uint32_t set, const R::StandardPbr::Parameters& parameters);

		void EnsureVisibility(std::uint32_t slots);

		RuntimeGraphicsProgram LoadDrawProgram(std::string_view name, const S::DescriptorSchemaDesc* bindlessSpace);

		S::GraphicsPipeline& GetPresentPipeline(S::Format format);

		// The frame held for a late acquire (async present), per frame slot.
		struct Held
		{
			std::unique_ptr<S::Texture> Texture;
			S::ResourceState State = S::ResourceState::Undefined;
		};

		std::vector<Held> heldFrames;
		// Frames of an unchanged shape reuse the compiled schedule, transients and descriptor tables.
		Swim::Render::RenderGraphCompileCache graphCache;
		Swim::Jobs::JobSystem* jobs = nullptr; // Parallel recording (RenderSettings::RecordingLists).
		Swim::Render::RenderGraphCompileCache presentGraphCache;

		Held& HeldFrame(std::uint32_t slot, std::uint32_t width, std::uint32_t height);

		void EnsureEnvironmentTargets(std::uint32_t resolution);

		// Last, so its tables go before the programs and layouts they were made for.
		RenderFeatureTableCache featureTableCache;
	};

} // namespace Engine
