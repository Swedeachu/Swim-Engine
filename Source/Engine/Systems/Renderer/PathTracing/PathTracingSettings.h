#pragma once
#include <cstdint>

namespace Swim::Render
{

	// How opaque surfaces are lit (RenderSettings::Lighting).
	enum class LightingTier : std::uint8_t
	{
		Raster,		// Forward+ with shadow maps, probes and screen-space effects.
		PathTraced, // Inline ray queries over the ray tracing scene; Raster where the device has none.
	};

	enum class PathTracingDebugView : std::uint8_t
	{
		None,
		Albedo,		 // Base colour of the first hit.
		Normal,		 // Shading normal of the first hit.
		Coverage,	 // Green: path traced; red: kept the raster colour (no ray tracing geometry there).
		Direct,		 // Direct light alone.
		Indirect,	 // Light after the first bounce alone.
		HistoryLength, // Accumulated frames (white = MaxHistory).
	};

	struct PathTracingSettings
	{
		std::uint32_t MaxBounces = 3;	   // Indirect bounces after the first hit (0: direct light only).
		std::uint32_t SamplesPerPixel = 1; // Paths per pixel per frame.
		// Local light candidates per shading point, resampled to one shadow ray (RIS, the
		// initial step of ReSTIR DI).
		std::uint32_t LightCandidates = 8;
		// Reservoirs reused from the previous frame (temporal ReSTIR DI): far fewer shadow rays
		// for many lights at the same noise.
		bool TemporalLightReuse = true;
		std::uint32_t MaxLightHistory = 8; // Temporal reservoir M cap.
		// Frames accumulated per pixel: high while the view is still (converges), lower in motion.
		std::uint32_t MaxHistory = 64;
		std::uint32_t MaxHistoryMoving = 12;
		float IndirectClamp = 24.0f; // Per-path luminance clamp after the first bounce; 0 = off (biased, kills fireflies).
		float SunAngularRadius = 0.00465f; // Radians: soft sun shadows.
		float RayDistance = 4096.0f;
		float SkyIntensity = 1.0f; // The sky seen by rays (the environment cube), relative to the raster sky.
		// Pixels whose traced first hit disagrees with the rasterized depth keep the raster colour
		// (geometry the scene has no ray tracing data for); false: always the traced result.
		bool KeepRasterWhereMissing = true;
		// DLSS ray reconstruction denoises and upscales the frame when the upscaler offers it and
		// upscaling is on; otherwise the temporal accumulation below.
		bool RayReconstruction = true;
		// Upscaled frames: the voxel textures' detail at the output size, traced unjittered and
		// put back on the frame (0: off, 1: full). Keeps texel edges sharp and still.
		float TexelDetail = 1.0f;
		bool Accumulate = true; // Temporal accumulation (the denoiser fallback).
		bool ReferenceMode = false; // No clamps, history never capped (ground truth while the view is still).
		PathTracingDebugView Debug = PathTracingDebugView::None;
		// New bottom-level structures built per frame, while most of the scene has its own (a new scene
		// gets all of them at once).
		std::uint32_t BlasBuildsPerFrame = 256;
		std::uint64_t BlasIndicesPerFrame = 3'000'000;
		std::uint64_t GeometryPoolBytes = 256ull << 20; // Vertices and indices of every ray tracing mesh.
		std::uint32_t MaxInstances = 65536;
	};

} // namespace Swim::Render
