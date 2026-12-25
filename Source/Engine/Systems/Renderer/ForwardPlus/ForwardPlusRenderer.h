#pragma once
#include "Engine/Systems/Renderer/ClusteredLighting/ClusterGraphResources.h"
#include <functional>
#include "Engine/Systems/Renderer/Environment/EnvironmentGraphResources.h"
#include "Engine/Systems/Renderer/ForwardPlus/ExternalGeometry.h"
#include "Engine/Systems/Renderer/ForwardPlus/ForwardPlusBindings.h"
#include "Engine/Systems/Renderer/ForwardPlus/ForwardPlusGraphResources.h"
#include "Engine/Systems/Renderer/ForwardPlus/ForwardPlusReference.h"
#include "Engine/Systems/Renderer/Geometry/GeometryGraphResources.h"
#include "Engine/Systems/Renderer/GpuMaterials/GpuMaterialGraphResources.h"
#include "Engine/Systems/Renderer/GpuScene/GpuRetainedBuffer.h"
#include "Engine/Systems/Renderer/GpuScene/GpuSceneGraphResources.h"
#include "Engine/Systems/Renderer/Lights/GpuLightGraphResources.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Engine/Systems/Renderer/Shadows/ShadowGraphResources.h"
#include "Engine/Systems/Renderer/Visibility/VisibilityDraws.h"
#include "Engine/Systems/Renderer/Visibility/VisibilityGraphResources.h"

#include <array>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <optional>
#include <string>
#include <vector>

namespace Swim::Render
{

	class GpuVisibility;

	// One compiled Forward+ variant (ClusteredForward.slang as SwimForwardOpaque or
	// SwimForwardTransparent) and a pipeline built from ForwardPlusRenderer::PipelineDesc.
	struct ForwardPlusProgram
	{
		Rhi::GraphicsPipeline* Pipeline = nullptr;
		Rhi::PipelineLayout* Layout = nullptr;
	};

	struct ForwardPlusRendererDesc
	{
		ForwardPlusProgram Opaque;
		ForwardPlusProgram Transparent;
		// Optional depth prepass (both or neither): DepthPrepass is SwimForwardDepth with
		// DepthPrepassPipelineDesc, OpaquePrepassed is SwimForwardOpaquePrepassed with
		// PrepassedPipelineDesc. With them the opaque bin is drawn twice: depth only, then
		// shaded with early depth tests and no depth writes, so every pixel runs the
		// lighting loop once instead of once per overlapping surface. Opaque is unused then.
		ForwardPlusProgram DepthPrepass;
		ForwardPlusProgram OpaquePrepassed;
		// Optional back-face depth (SwimForwardBackDepth with DepthPrepassPipelineDesc): with
		// it and ForwardPlusTargets::BackDepth, the Opaque bin is drawn once more keeping only
		// back faces, so screen-space effects know how thick each visible surface is.
		ForwardPlusProgram BackDepth;
		// Optional deferred local lights (all or none, with the depth prepass):
		// OpaqueDeferred is SwimForwardOpaqueDeferred with DeferredPipelineDesc, the compute
		// program ForwardLocalLights.slang. See ForwardPlusFrame::DeferLocalLights.
		ForwardPlusProgram OpaqueDeferred;
		// Optional lean variants, for frames whose ForwardPlusTargets::Outputs is not All: the
		// same programs with LeanPipelineDesc. Index 0 is ForwardPlusOutputs::ColorAndNormal,
		// 1 is Color; OpaquePrepassedLean is needed only with the depth prepass. TransparentLean
		// writes colour alone and serves both.
		std::array<ForwardPlusProgram, 2> OpaqueLean;
		std::array<ForwardPlusProgram, 2> OpaquePrepassedLean;
		ForwardPlusProgram TransparentLean;
		Rhi::ComputePipeline* LocalLightsPipeline = nullptr;
		Rhi::PipelineLayout* LocalLightsLayout = nullptr;
		Rhi::ComputePipeline* SortPipeline = nullptr; // ForwardTransparentSort.slang.
		Rhi::PipelineLayout* SortLayout = nullptr;
		// IndirectCount needs GraphicsCapabilities::IndirectCount; ZeroFilledIndirect
		// needs VisibilityFrameDesc::ZeroUnusedCommands (see VisibilityDraws.h).
		VisibilityDrawPath DrawPath = VisibilityDrawPath::IndirectCount;
		std::string DebugName = "Forward+";
	};

	// A GeometryHeap page pair one index-page slot draws from: every mesh visibility
	// bins into slot s must keep its indices (32-bit) in PageSlots[s].IndexPage and its
	// StandardVertex vertices in PageSlots[s].VertexPage.
	struct ForwardPlusPageSlot
	{
		std::uint32_t IndexPage = 0;
		std::uint32_t VertexPage = 0;
	};

	// Everything one view's Forward+ frame reads, as recorded earlier in the same graph.
	struct ForwardPlusFrame
	{
		const GpuSceneGraphResources* Scene = nullptr;
		const GeometryGraphResources* Geometry = nullptr;
		const VisibilityGraphResources* Visibility = nullptr; // Single or early phase, with ForwardPlusBinCount material bins.
		// Two-phase occlusion (only when Visibility is an early phase; then the depth prepass, one
		// sample and a sampleable depth are required). With it,
		// Visibility is the early phase: its opaque bin is prepassed, then LateVisibility is called
		// once with the depth so far and returns the late phase (built against that depth's HZB),
		// whose opaque bin gets a second prepass. The opaque pass draws both sets.
		// TransparentVisibility (a Single phase, required with LateVisibility) supplies the
		// transparent bin, so the back-to-front sort sees every transparent draw at once.
		std::function<const VisibilityGraphResources*(RenderGraph& graph, GraphTexture depth)> LateVisibility;
		const VisibilityGraphResources* TransparentVisibility = nullptr;
		std::vector<ForwardPlusPageSlot> PageSlots;			  // Same order as VisibilityFrameDesc::IndexPages.
		const GpuMaterialGraphResources* Materials = nullptr;
		Rhi::DescriptorTable* Bindless = nullptr; // BindlessResourceTable::GetTable() (ForwardPlusBindlessSpace).
		// Textures of the bindless table that passes of the same graph write (live views):
		// declared as reads by every pass that may sample them through it.
		std::vector<GraphTexture> BindlessTextures;
		const GpuLightGraphResources* Lights = nullptr;
		const ClusterGraphResources* Clusters = nullptr; // Built for this view and viewport.
		// Optional image-based lighting; BrdfLut is required with it. Without it the
		// renderer binds 1x1 zero stand-ins and clears ForwardViewFlagEnvironment. A
		// BrdfLut alone (item 76) is still bound and sets ForwardViewFlagBrdfLut, so the
		// specular reflectance target (and screen-space reflections) work without IBL.
		const EnvironmentGraphResources* Environment = nullptr;
		std::optional<GraphTexture> BrdfLut;
		// Optional shadows (ShadowRenderer::Record earlier in the graph). Without them the
		// renderer binds a 1x1 atlas and one empty record and clears ForwardViewFlagShadows.
		const ShadowGraphResources* Shadows = nullptr;
		ForwardPlusView View;
		// The transparent sort and pass (off: only the opaque result; profiling).
		bool Transparent = true;
		// Whether any engine material blends. Off: no transparent cull is needed (TransparentVisibility
		// may be null), and the sort, scene copy and engine draws are skipped; external transparent
		// layers still draw.
		bool EngineTransparent = true;
		// Shade the clustered local lights in a compute pass after the opaque pass instead of
		// in its fragment stage (needs the renderer's deferred programs and a Color target with
		// Storage usage; otherwise ignored). Same result; transparent draws keep the loop.
		bool DeferLocalLights = false;
		// Draw the renderer's depth prepass (when it has one). Small views whose cost is the
		// geometry, not the shading (reflection captures), skip it: one geometry pass, not two.
		bool DepthPrepass = true;
		// Pass-name prefix for this frame (empty: the renderer's DebugName).
		std::string DebugName;
		// Draws added to the depth prepass, opaque and transparent passes after the
		// renderer's own. Opaque external draws turn DeferLocalLights off for the frame (their
		// pipelines target the seven forward targets).
		std::vector<ExternalGeometryDraws> External;
		// Called once between the depth prepass and the opaque pass with the prepass depth
		// (empty when no prepass ran; multisampled in a multisampled frame); passes it records
		// run before the opaque pass.
		std::function<void(RenderGraph& graph, std::optional<GraphTexture> prepassDepth)> BeforeOpaque;
		// Called once right after the opaque pass and deferred local lights (only when this
		// frame draws them), with the colour and depth targets: a background drawn where the
		// depth is still the clear value shades only the pixels no geometry covers.
		std::function<void(RenderGraph& graph, GraphTexture color, GraphTexture depth)> AfterOpaque;
		// Called once after the opaque result (and deferred local lights), before the
		// transparent sort, with the colour and depth targets; passes it records run there.
		// The copies it returns are read by the transparent pass and handed to its external
		// draws (ExternalDrawContext::Scene).
		std::function<ExternalSceneCopy(RenderGraph& graph, GraphTexture color, GraphTexture depth)> BeforeTransparent;
		// Runs first, before the BeforeSceneCopy layer and the copy: passes that add to the
		// opaque scene colour in place (sky effects the transparent layers cover).
		std::function<void(RenderGraph& graph, GraphTexture color, GraphTexture depth)> BeforeTransparentLayers;
		// The depth prepass, opaque pass and deferred local lights (off: the targets already
		// hold the opaque result, a multisampled frame's resolve; only the back depth and the
		// transparent sort and pass run). BeforeOpaque is not called without them.
		bool Opaque = true;
		// Draw only this part of the opaque and transparent passes (a portal view's visible
		// rectangle). Clears still cover the whole targets.
		std::optional<Rhi::ScissorRect> Scissor;
	};

	// Viewport-sized render targets (the cluster grid's viewport).
	struct ForwardPlusTargets
	{
		GraphTexture Color; // RGBA16Float, ColorAttachment: linear HDR radiance.
		GraphTexture
			ObjectId;		// R32Float, ColorAttachment: GpuInstanceRecord::ObjectId + 1 of opaque pixels (exact below 2^24), 0 elsewhere.
		GraphTexture Depth; // D32Float (reverse-Z), DepthStencilAttachment.
		// Item 75: RG16Float, ColorAttachment: opaque pixels' motion (current minus previous
		// UV, ForwardPlus::MotionVector), 0 elsewhere. Without one, a transient target is used.
		std::optional<GraphTexture> Velocity;
		// Item 76, for screen-space effects; transient targets stand in when absent:
		//  - Normal (RGBA16Float, ColorAttachment): opaque pixels' world-space shading
		//    normal (xyz, after normal mapping and back-face flips) and perceptual
		//    roughness (w); 0 elsewhere;
		//  - Indirect (RGBA16Float, ColorAttachment): opaque pixels' ambient + IBL
		//    radiance (rgb, ForwardPlus::IndirectRadiance), scaled by the transmittance of
		//    the transparent layers blended over them; 0 elsewhere. Ambient occlusion
		//    removes a fraction of exactly this part of Color.
		std::optional<GraphTexture> Normal;
		std::optional<GraphTexture> Indirect;
		// Item 76, for screen-space reflections; transient targets stand in when absent,
		// both scaled by the transmittance of the transparent layers like Indirect:
		//  - Reflectance (RGBA16Float, ColorAttachment): opaque pixels' split-sum
		//    specular reflectance (rgb, ForwardPlus::SpecularEnvironment), the weight a
		//    reflected radiance is multiplied by; 0 elsewhere;
		//  - Specular (RGBA16Float, ColorAttachment): opaque pixels' specular IBL radiance
		//    (rgb), the part of Indirect a screen-space reflection replaces; 0 elsewhere.
		std::optional<GraphTexture> Reflectance;
		std::optional<GraphTexture> Specular;
		// Optional (needs ForwardPlusRendererDesc::BackDepth): D32Float, DepthStencilAttachment:
		// the reverse-Z depth of the nearest opaque back face per pixel (0 where none), cleared
		// and written by a pass after the opaque one. Screen-space reflections take each
		// surface's thickness from it (ScreenSpace::SurfaceThickness).
		std::optional<GraphTexture> BackDepth;
		// Every target but BackDepth has this sample count; the renderer's pipelines must have
		// been created with it. Multisampled targets run without deferred local lights, hand
		// BeforeOpaque the multisampled prepass depth, and set
		// ForwardViewFlagAlphaToCoverage (alpha-masked materials write their coverage).
		Rhi::SampleCount Samples = Rhi::SampleCount::X1;
		bool Clear = true; // Clear color/id/depth first; otherwise load them.
		// With Clear off: still clear every target but Color and Depth (the sky pass before
		// the frame writes only those, instead of storing zeros to six more targets per pixel).
		bool ClearAuxiliary = false;
		std::array<float, 4> ClearColor{ 0, 0, 0, 0 };
		// The targets something later reads this frame. Targets outside the set are neither
		// attached nor written (they may be absent; a supplied one is left untouched), and
		// with anything but All local lights are shaded in the opaque pass. Needs SupportsLean.
		ForwardPlusOutputs Outputs = ForwardPlusOutputs::All;
	};

	// Clustered Forward+ (critical-path items 66 and 67). Per view, Record schedules:
	//  0. (optional) depth prepass of the Opaque bin, see ForwardPlusRendererDesc;
	//  1. opaque: every Opaque-bin draw of every page slot, GPU-driven from the
	//     visibility commands, shaded by ClusteredForward.slang (StandardPbr resolve,
	//     directional + clustered local lights, ambient, IBL, emission), writing
	//     color, object id, motion vectors (jittered rasterization, item 75), normal +
	//     roughness, indirect radiance, specular reflectance and specular IBL radiance
	//     (item 76), and depth;
	//  2. sort: one group per page slot orders the Transparent bin back to front by
	//     bounds-center depth (deterministic tie-breaks) into compacted commands;
	//  3. transparent: the sorted draws, blended (premultiplied alpha) over the
	//     opaque result, depth-tested without depth writes; the indirect, reflectance
	//     and specular targets are scaled by each layer's transmittance.
	// No per-object CPU light or draw list exists anywhere in the frame.

	class ForwardPlusRenderer
	{

	  public:

		static constexpr Rhi::Format ColorFormat = Rhi::Format::RGBA16Float;
		// The colour target of ForwardPlusOutputs::CompactColor: no alpha, half the bytes.
		static constexpr Rhi::Format CompactColorFormat = Rhi::Format::R11G11B10Float;
		// Float so it can be cleared (the RHI clears only float and normalized targets).
		static constexpr Rhi::Format ObjectIdFormat = Rhi::Format::R32Float;
		static constexpr Rhi::Format VelocityFormat = Rhi::Format::RG16Float;
		static constexpr Rhi::Format NormalFormat = Rhi::Format::RGBA16Float;	   // Item 76: world shading normal + roughness.
		static constexpr Rhi::Format IndirectFormat = Rhi::Format::RGBA16Float;	   // Item 76: ambient + IBL radiance.
		static constexpr Rhi::Format ReflectanceFormat = Rhi::Format::RGBA16Float; // Item 76 (SSR): specular reflectance.
		static constexpr Rhi::Format SpecularFormat = Rhi::Format::RGBA16Float;	   // Item 76 (SSR): specular IBL radiance.
		static constexpr Rhi::Format MaterialFormat = Rhi::Format::RGBA16Float;	   // Deferred local lights: base colour, metalness.

		// Pipeline state of a variant: both rasterize both faces (single-sided
		// materials discard back faces in the shader, so mirrored transforms work),
		// test depth with the canonical reverse-Z compare, and use the RHI's +Y-up
		// counter-clockwise front faces. Opaque writes depth and seven targets (color,
		// object id, velocity, normal, indirect, reflectance, specular); Transparent
		// writes color, indirect, reflectance and specular, premultiplied One /
		// OneMinusSourceAlpha, and never writes depth.
		static Rhi::GraphicsPipelineDesc PipelineDesc(ForwardPlusBin bin, Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout);

		// Depth prepass: no color targets, depth test + write (canonical reverse-Z compare).
		static Rhi::GraphicsPipelineDesc DepthPrepassPipelineDesc(Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout);

		// Opaque shading after the prepass: the Opaque state without depth writes (the
		// GreaterEqual compare passes exactly the prepass's nearest surface).
		static Rhi::GraphicsPipelineDesc PrepassedPipelineDesc(Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout);

		// The prepassed state with an eighth target (MaterialFormat) for deferred local lights.
		static Rhi::GraphicsPipelineDesc DeferredPipelineDesc(Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout);

		// An Opaque, Prepassed or Transparent desc with its first `targets` colour targets alone
		// (ForwardPlusOpaqueTargetCount or ForwardPlusTransparentTargetCount; fragment outputs
		// past them are dropped).
		static Rhi::GraphicsPipelineDesc LeanPipelineDesc(Rhi::GraphicsPipelineDesc pipeline, std::uint32_t targets);
		// An Opaque or Prepassed desc drawing colour alone in CompactColorFormat.
		static Rhi::GraphicsPipelineDesc CompactPipelineDesc(Rhi::GraphicsPipelineDesc pipeline);

		bool SupportsLean(ForwardPlusOutputs outputs) const
		{
			if (outputs == ForwardPlusOutputs::All)
			{
				return true;
			}

			const auto i = outputs == ForwardPlusOutputs::ColorAndNormal ? 0u : 1u;
			return desc.OpaqueLean[i].Pipeline && desc.TransparentLean.Pipeline &&
				(!UsesDepthPrepass() || desc.OpaquePrepassedLean[i].Pipeline);
		}

		bool SupportsDeferredLocalLights() const { return desc.OpaqueDeferred.Pipeline != nullptr && desc.LocalLightsPipeline != nullptr; }

		bool UsesDepthPrepass() const { return desc.DepthPrepass.Pipeline != nullptr; }

		// Whether a frame drawn into these targets can use two-phase occlusion
		// (ForwardPlusFrame::LateVisibility): a depth prepass, one sample and a sampleable depth.
		bool SupportsTwoPhaseOcclusion(const RenderGraph& graph, const ForwardPlusTargets& targets) const;

		bool SupportsBackDepth() const { return desc.BackDepth.Pipeline != nullptr; }

		// Draw capacities for GpuVisibilityDesc::MaterialBinCapacities.
		static std::vector<std::uint32_t> VisibilityBinCapacities(std::uint32_t opaque, std::uint32_t transparent);

		// Routes a material set to its bin (ForwardPlus::MaterialBin).
		static void RouteMaterial(GpuVisibility& visibility, std::uint32_t materialSet, const StandardPbr::Parameters& parameters);

		// Throws std::invalid_argument when a program is missing. Creates the linear
		// clamp sampler the environment lookups use.
		ForwardPlusRenderer(Rhi::Device& device, ForwardPlusRendererDesc desc);

		~ForwardPlusRenderer();

		ForwardPlusRenderer(const ForwardPlusRenderer&) = delete;

		ForwardPlusRenderer& operator=(const ForwardPlusRenderer&) = delete;

		// Throws std::invalid_argument for missing inputs, targets that are not
		// viewport-sized with the formats above and ForwardPlusTargets::Samples (BackDepth:
		// one sample), visibility bins that do not match
		// ForwardPlusBinCount x PageSlots, a transparent capacity above
		// ForwardTransparentSortBindings::MaxDraws, or an invalid view.
		ForwardPlusGraphResources Record(RenderGraph& graph, const ForwardPlusFrame& frame, const ForwardPlusTargets& targets) const;

		Rhi::Sampler& GetEnvironmentSampler() const { return *environmentSampler; }

	  private:
		struct Recording;

		void PrepareFrame(Recording& r) const;
		void BindEnvironment(Recording& r) const;
		void BindShadows(Recording& r) const;
		void RecordDepthPrepass(Recording& r, std::size_t set, bool loadDepth) const;
		void RecordBackDepth(Recording& r) const;
		void RecordOpaque(Recording& r) const;
		void RecordLocalLights(Recording& r) const;
		void RecordTransparentSort(Recording& r) const;
		// Layer BeforeSceneCopy: only external draws, before the scene copy.
		void RecordTransparent(Recording& r, ExternalGeometryPass layer = ExternalGeometryPass::Transparent) const;

		// 1x1 zero stand-ins bound when a frame has no environment, BRDF LUT or shadows. They
		// are filled by one upload the first time a graph needs them and imported after that,
		// so frames without those features record no stand-in passes. Imported once per graph
		// (several views of one frame share the handle).
		enum NullTexture : std::size_t
		{
			NullEnvironment,
			NullBrdfLut,
			NullShadowAtlas,
			NullTextureCount
		};

		GraphTexture ImportNullTexture(RenderGraph& graph, NullTexture which) const;

		// Per-frame records kept in persistent buffers by name (one per view the frames name), so
		// the draw tables that bind them stay the same from frame to frame.
		GraphBuffer Retained(RenderGraph& graph, const std::string& name, std::span<const std::byte> bytes) const;

		ForwardPlusRendererDesc desc;
		std::unique_ptr<Rhi::Sampler> environmentSampler;
		std::array<std::unique_ptr<Rhi::Texture>, NullTextureCount> nullTextures;
		mutable std::mutex nullMutex;
		mutable std::array<bool, NullTextureCount> nullReady{};
		mutable std::uint64_t nullGraph = 0;
		mutable std::array<std::optional<GraphTexture>, NullTextureCount> nullHandles;
		Rhi::Device* device = nullptr;
		mutable std::mutex retainedMutex;

		// One graph may record the same named frame several times (a probe captures up to six
		// faces a frame): each recording takes the next buffer, since a graph imports a buffer once.
		struct RetainedSet
		{
			std::vector<std::unique_ptr<GpuRetainedBuffer>> Buffers;
			std::uint64_t Graph = 0;
			std::size_t Used = 0;
		};

		mutable std::unordered_map<std::string, RetainedSet> retained;

	};

} // namespace Swim::Render
