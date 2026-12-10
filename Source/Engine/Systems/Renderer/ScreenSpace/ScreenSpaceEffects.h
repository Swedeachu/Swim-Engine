#pragma once
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceBindings.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceGraphResources.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceReference.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceSettings.h"

#include <string>

namespace Swim::Render
{

	// One compiled screen-space program.
	struct ScreenSpaceProgram
	{
		Rhi::ComputePipeline* Pipeline = nullptr;
		Rhi::PipelineLayout* Layout = nullptr;
		std::uint32_t Space = 0;
	};

	struct ScreenSpaceEffectsDesc
	{
		ScreenSpaceProgram AmbientOcclusion; // SwimScreenSpaceAo
		ScreenSpaceProgram Blur;			 // SwimScreenSpaceBlur
		ScreenSpaceProgram Composite;		 // SwimScreenSpaceComposite
		// SwimScreenSpaceCompositeHalf; optional: the composite with the checkerboard tap cache
		// (ReflectionSettings::HalfTapCache), used only while it is on.
		ScreenSpaceProgram CompositeHalf;
		ScreenSpaceProgram Reflection;		 // SwimScreenSpaceReflection; optional unless reflections are enabled.
		ScreenSpaceProgram ReflectionTemporal; // SwimScreenSpaceReflectionTemporal; optional (ScreenSpaceFrame::ReflectionTemporal).
		// SwimScreenSpaceLinearDepth; optional (needs Rhi StorageImageExtendedFormats): the AO
		// and its blur read a half-precision view distance instead of the depth.
		ScreenSpaceProgram LinearDepth;
		// Linear clamp with mips: the composite's probe sampler (a stand-in binding without probes).
		Rhi::Sampler* ProbeSampler = nullptr;
		std::string DebugName = "Screen space";
	};

	struct ScreenSpaceFrame
	{
		GraphTexture Color;	   // HDR scene color: RGBA16Float, Sampled, single-sample 2D.
		GraphTexture Depth;	   // Same size, Sampled: D32Float (depth aspect) or R32Float, reverse-Z.
		GraphTexture Normal;   // Same size, Sampled, RGBA16Float: ForwardPlusTargets::Normal.
		GraphTexture Indirect; // Same size, Sampled, RGBA16Float: ForwardPlusTargets::Indirect.
		// Required with reflections on: same size, Sampled, RGBA16Float.
		std::optional<GraphTexture> Reflectance; // ForwardPlusTargets::Reflectance.
		std::optional<GraphTexture> Specular;	 // ForwardPlusTargets::Specular.
		// Optional, with reflections on: the previous frame's finished color (same size,
		// RGBA16Float; TemporalAntiAliasing::ImportPreviousOutput) and this frame's motion
		// vectors (RG16Float, ForwardPlusTargets::Velocity). With both, reflections show
		// what the hit looked like last frame including its own reflections.
		std::optional<GraphTexture> History;
		std::optional<GraphTexture> Velocity;
		// Optional, with reflections on: ForwardPlusTargets::BackDepth (same size, D32Float):
		// surfaces get their real thickness (ScreenSpace::SurfaceThickness) instead of
		// Settings.Reflections.Thickness, and rays that reach a surface from its hidden side
		// report RejectedHit and fall back.
		std::optional<GraphTexture> BackDepth;
		// Optional: the local reflection probes the composite falls back to where the
		// screen-space ray found nothing (ReflectionProbeRenderer's prefiltered atlas as a
		// cube array, the active GpuReflectionProbeRecords, and the object-id target that
		// routes object probes). Works with SSR off too (probes over the environment).
		struct ProbeInputs
		{
			GraphTexture Cubes;		  // Cube-compatible RGBA16Float array, Sampled, MipCount mips.
			GraphBuffer Records;	  // Count GpuReflectionProbeRecords.
			GraphTexture ObjectId;	  // ForwardPlusTargets::ObjectId (R32Float, same size as Color).
			std::uint32_t Count = 0;  // 1 .. MaxReflectionProbes.
			std::uint32_t MipCount = 1;
		};
		std::optional<ProbeInputs> Probes;
		// Optional: planar reflections (PlanarReflectionRenderer's atlas and the active
		// GpuPlanarReflectionRecords). They replace the probes and the environment on the mirrors
		// they cover, and SSR only where their texels are coarser than the screen's. Works with
		// SSR off too.
		struct PlanarInputs
		{
			GraphTexture Atlas;		 // RGBA16Float 2D array, Sampled.
			GraphBuffer Records;	 // Count GpuPlanarReflectionRecords.
			GraphTexture ObjectId;	 // ForwardPlusTargets::ObjectId (sphere caps match their owner).
			std::uint32_t Count = 0; // 1 .. ScreenSpaceMaxPlanar.
		};
		std::optional<PlanarInputs> Planar;
		// Optional (needs ScreenSpaceEffectsDesc::ReflectionTemporal and Velocity): the temporal
		// reflection filter. After the composite, the reflection term (what replaced the specular
		// IBL) is blended with last frame's filtered term at the reprojected position, clamped to
		// this frame's 3x3 neighbourhood, and written into Next (RGBA16Float, Storage | Sampled,
		// same size) for the next frame. Previous is read only when given.
		struct ReflectionHistoryInputs
		{
			std::optional<GraphTexture> Previous; // Last frame's Next (Sampled, same size).
			GraphTexture Next;
			float Blend = 0.4f; // Weight of this frame's term.
		};
		std::optional<ReflectionHistoryInputs> ReflectionTemporal;
		// Optional: the texture the finished colour goes into (Output then names it), instead of
		// a new one. RGBA16Float, same size, with OutputDesc's usage. Not used when nothing is
		// recorded (Passthrough).
		std::optional<GraphTexture> Output;
		ScreenSpaceView View;					 // The camera the inputs were rendered with, including their jitter.
		ScreenSpaceSettings Settings;
		std::uint32_t NoiseFrame = 0; // Rotates the AO noise; pass the frame index when TAA follows.
	};

	// Screen-space ambient occlusion, reflections and fog (critical-path item 76), as
	// graph-scheduled compute between Forward+ and TAA:
	//  1. GTAO: cosine-weighted horizon-based visibility from depth and the Forward+
	//     normals (R32Float, unclamped);
	//  2. a 5x5 depth-aware blur, then clamp and power (R32Float);
	//  3. reflections: one mirror ray per pixel marched through the depth buffer; the
	//     hit's color (with AO applied) and a confidence (RGBA16Float);
	//  4. composite: removes the occluded share of the indirect radiance Forward+ wrote
	//     (never direct light or emission), replaces the specular IBL by the reflection
	//     where one was found, then applies exponential height fog with a sun
	//     in-scattering lobe, into a new RGBA16Float color.
	// Disabled AO skips passes 1-2 and disabled reflections pass 3 (1x1 stand-ins keep the
	// composite's table complete); with everything off nothing is recorded and the input
	// color is returned. ScreenSpaceReference.h is the CPU definition.
	class ScreenSpaceEffects
	{

	  public:

		// Throws std::invalid_argument when the AO, blur or composite program is missing.
		explicit ScreenSpaceEffects(ScreenSpaceEffectsDesc desc);

		// Throws std::invalid_argument for invalid settings or view, inputs that break the
		// frame contract, or reflections without the reflection program or the
		// reflectance and specular inputs.
		ScreenSpaceGraphResources Record(RenderGraph& graph, const ScreenSpaceFrame& frame) const;

		static Rhi::TextureDesc OcclusionDesc(std::uint32_t width, std::uint32_t height);

		static Rhi::TextureDesc OutputDesc(std::uint32_t width, std::uint32_t height); // Also the reflection target.

	  private:
		struct Recording;

		void ValidateInputs(Recording& r) const;

		void ValidateCaptureInputs(Recording& r) const;

		void ValidateReflectionInputs(Recording& r) const;
		void RecordAmbientOcclusion(Recording& r) const;
		void RecordReflections(Recording& r) const;
		void PrepareProbeInputs(Recording& r) const;
		void PreparePlanarInputs(Recording& r) const;
		void CreateReflectionTerm(Recording& r) const;
		void RecordComposite(Recording& r) const;
		void RecordReflectionTemporal(Recording& r) const;

		ScreenSpaceEffectsDesc desc;

	};

} // namespace Swim::Render
