#pragma once

#include "Engine/Systems/Renderer/Environment/ProceduralSky.h"
#include "Engine/Systems/Renderer/Features/Glint.h"
#include "Engine/Systems/Renderer/Features/ScreenLookSettings.h"
#include "Engine/Systems/Renderer/ForwardPlus/ForwardPlusRecords.h"
#include "Engine/Systems/Renderer/GpuScene/RenderObjectFlags.h"
#include "Engine/Systems/Renderer/PostProcess/PostProcessSettings.h"
#include "Engine/Systems/Renderer/PathTracing/PathTracingSettings.h"
#include "Engine/Systems/Renderer/Reflections/PlanarReflectionTypes.h"
#include "Engine/Systems/Renderer/Reflections/ReflectionProbeTypes.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceSettings.h"
#include "Engine/Systems/Renderer/Shadows/ShadowPlanner.h"
#include "Engine/Systems/Renderer/Temporal/MotionBlurSettings.h"
#include "Engine/Systems/Renderer/Temporal/TemporalSettings.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Engine
{

	struct ColorLut; // ScreenGrade.h.

	// How the frame is anti-aliased. Fxaa and Smaa1x run on the display-referred frame after
	// tone mapping (no history, no jitter, nothing smears); Taa resolves jittered history.
	enum class AntiAliasingMode : std::uint8_t
	{
		Off,
		Fxaa,
		Smaa1x,
		Taa,
	};

	// Machine-learned upscaling (RenderSettings::Upscaling): the scene renders smaller and the
	// device's upscaler (Rhi::Device::GetUpscaler: NVIDIA DLSS on D3D12) reconstructs the frame
	// from its jittered history, in place of TAA. Native keeps the frame's size (DLAA); Auto picks
	// by the frame's height (Quality to 1080p, Balanced to 1440p, Performance to 2160p, Ultra
	// Performance above). Without an upscaler, frames render with TAA at full size.
	enum class UpscalingMode : std::uint8_t
	{
		Off,
		Native,
		Quality,
		Balanced,
		Performance,
		UltraPerformance,
		Auto,
	};

	// Generated frames between rendered ones (the device's frame generator: DLSS frame
	// generation). Fixed shows FrameGeneration.Frames generated frames per rendered one; Dynamic
	// picks the count each frame to reach FrameGeneration.TargetFps (where supported, else
	// Fixed). Needs the low-latency mode, which it turns on.
	enum class FrameGenerationSetting : std::uint8_t
	{
		Off,
		Fixed,
		Dynamic,
	};

	// The render queue's latency (NVIDIA Reflex): On keeps the CPU just ahead of the GPU;
	// Boost also keeps the GPU's clocks up when it is not the bottleneck.
	enum class LowLatencyMode : std::uint8_t
	{
		Off,
		On,
		Boost,
	};

	struct FrameGenerationSettings
	{
		FrameGenerationSetting Mode = FrameGenerationSetting::Off;
		std::uint32_t Frames = 1; // Generated per rendered frame (1 = 2x), capped by the device.
		float TargetFps = 0.0f;	  // Dynamic: the presented rate to reach (0: the display's refresh rate).
		// Menus and loading screens: generated frames of a still or UI-only screen only add lag
		// and artifacts. Resumes without a stall.
		bool Paused = false;
	};

	// The first-person overlay layer (RenderObjectFlags::Overlay on MeshRenderer::Flags):
	// held items and arms drawn in front of the whole scene with their own projection.
	struct OverlaySettings
	{
		float FieldOfView = 0.0f; // Vertical, degrees; 0 = the camera's.
		float Near = 0.01f;		  // Near plane (metres) of the overlay's depth.
	};

	// Every runtime rendering switch (Phase 23). The FrameRenderer reads it each frame;
	// panels and the console edit it live. Invalid values are clamped by Sanitize.
	struct RenderSettings
	{
		// Everything that describes a place back to its default: sky, clouds, ambient light, fog, rain,
		// exposure and tone, colour grade and screen effects. How it is rendered (shadows, resolution,
		// anti-aliasing, which effects run) stays. A scene that shows one place after another calls this
		// before dressing for the next, so that nothing of the last one is left: a field added here
		// later is covered for all of them.
		void ResetEnvironment();

		// Lighting.
		std::array<float, 3> Ambient{ 0.015f, 0.017f, 0.02f };
		// Full bright (accessibility, night vision): the lowest diffuse light any opaque
		// surface lit by the forward passes receives, as radiance on a white surface (0: off;
		// about 0.3-1 for a scene that is never dark). Lit and shadowed areas keep their
		// difference above the floor, and the floor itself is shaded by the normal.
		float MinimumLight = 0.0f;
		// Distance fog the standard-material surfaces of the forward passes (opaque and
		// transparent, emission included) apply to themselves, by their distance from the camera
		// position, so scene objects fade like geometry that fogs itself (a render feature can
		// match it with ForwardApplySurfaceFog in ForwardFrame.slang). RenderObjectFlags::Overlay
		// objects never fog. Colour is linear radiance; distances are metres. Off by default.
		// Independent of the screen-space scene fog (ScreenSpace.Fog): with that on, leave this off.
		DistanceFogSettings SurfaceFog{};
		// With SurfaceFog: fade into the procedural sky drawn behind each surface (Sky, its
		// intensity, rotation and SkyBackgroundGround, as the sky background draws it) instead of
		// SurfaceFog.Color. Only while SkyBackground draws the procedural sky; without it, or with
		// a FrameRenderer::SetSkyCubemap sky, SurfaceFog.Color is used.
		bool SurfaceFogIntoSky = false;
		// The sheen of glinting materials (MaterialDesc::Glint) and UI images (UiImage::Glint):
		// Procedural (enhanced) or Texture (the classic scrolling layers of the texture given to
		// FrameRenderer::SetGlintTexture), or Off.
		GlintSettings Glint;
		// Rain on the surfaces whose material asks for it (MaterialDesc::Rain), in the raster and
		// path traced views alike. All zero (the default) is dry and costs nothing. The drops in
		// the air are the Weather feature's; a game usually feeds it Weather::GetWetness.
		struct SurfaceRainSettings
		{
			float Wetness = 0.0f; // 0 dry .. 1 soaked.
			float Rate = 0.0f;	  // 0..1: how many drops ring the puddles and run down the walls.
			float Puddles = 0.5f; // 0..1: how much of level ground holds standing water.
		};
		SurfaceRainSettings Rain;
		bool Environment = true;   // Image-based lighting from the procedural sky.
		bool SkyBackground = true; // Draw the sky behind the scene (else ClearColor).
		// Linear radiance scale of a FrameRenderer::SetSkyCubemap sky (its sRGB colours at 1).
		float SkyCubemapIntensity = 1.0f;
		std::array<float, 3> ClearColor{ 0.02f, 0.02f, 0.025f };
		Swim::Render::Environment::ProceduralSky Sky{};
		// The colour the sky background draws below the horizon, when set; lighting and the
		// reflection fallback keep Sky.GroundColor. (A scene on a large floor can light and
		// reflect with a floor-coloured ground while the visible void stays sky blue.)
		std::optional<std::array<float, 3>> SkyBackgroundGround;
		// Drifting clouds painted into the sky background (not into lighting or reflections).
		struct SkyCloudSettings
		{
			float Cover = 0.0f; // 0 none .. 1 overcast.
			float Drift = 0.0f; // Advance it with the time: seconds of wind.
			float Seed = 0.0f;  // Another sky.
		};
		SkyCloudSettings SkyClouds;
		float EnvironmentIntensity = 1.0f;
		float EnvironmentRotation = 0.0f; // Radians about +Y.
		OverlaySettings Overlay{};
		// View groups (RenderObjectFlags::ViewGroup0-3) the main view leaves out. They still
		// cast shadows and show in mirrors, probes and the views through portals: with a
		// first-person overlay model, this is the body and the model in its hands.
		Swim::Render::RenderObjectFlags HiddenViewGroups = Swim::Render::RenderObjectFlags::None;
		std::uint32_t EnvironmentResolution = 128;
		// How often (seconds) the environment is re-recorded while a render feature draws
		// into it (RenderFeature::ContributesToEnvironment, e.g. drifting clouds); 0 = every frame.
		float EnvironmentRefreshSeconds = 0.5f;
		// Whether those feature contributions also change the ambient (SH irradiance) light.
		// Off, they show only in reflections and the ambient stays the clear sky's (bright
		// clouds otherwise lift every shadow).
		bool EnvironmentFeatureAmbient = false;

		// Local reflection probes (RenderFrameInput::ReflectionProbes): the layer between
		// screen-space reflections and the global environment.
		Swim::Render::ReflectionProbeSettings ReflectionProbes{};

		// Planar reflections (RenderFrameInput::PlanarReflectors): sharp, current mirrors on top
		// of the hierarchy, captured at a fraction of their screen size, shared between
		// coplanar faces and re-rendered only when they need it.
		Swim::Render::PlanarReflectionSettings PlanarReflections{};

		// How opaque surfaces are lit. PathTraced (where the device has inline ray queries:
		// FrameRenderer::SupportsPathTracing) traces every pixel the ray tracing scene covers and
		// switches off what the traces replace (shadow maps, screen-space AO and reflections,
		// probes, planar reflections, MSAA); without the support it renders as Raster.
		Swim::Render::LightingTier Lighting = Swim::Render::LightingTier::Raster;
		Swim::Render::PathTracingSettings PathTracing{};

		// Shadows.
		bool Shadows = true;
		// Keep directional cascades between frames: cascade 1 is redrawn every second frame,
		// the others every fourth (sooner when the camera or light moves enough); see
		// FrameRenderer's PlanShadowCache.
		bool ShadowCascadeCache = true;
		// With the cascade cache: static casters (RenderObjectFlags::Static objects and
		// ExternalGeometryDraws::StaticShadow draws) are kept in a second atlas and redrawn only
		// when the cascade moves or they change; each cascade refresh copies them and draws the
		// dynamic casters on top.
		bool ShadowStaticLayer = true;
		// With the static layer: every cascade redraws its dynamic casters every frame (moving
		// shadows never lag); the static layer still follows the cascade's own refreshes.
		bool ShadowDynamicEveryFrame = false;
		Swim::Render::ShadowSettings Shadow{};

		// Clustered lights.
		std::uint32_t ClusterTileSize = 64;
		std::uint32_t ClusterSlices = 32;
		float ClusterFar = 200.0f;
		std::uint32_t MaxLightsPerCluster = 128; // Heatmap full scale only: cluster light sets are bitmasks, never truncated.

		// Profiling switches: every one of these defaults to the normal frame.
		bool LocalLights = true;		// Point and spot lights (off: only directional lights are uploaded).
		// Point and spot lights shaded in a compute pass after the opaque pass (same result;
		// no helper lanes, a small high-occupancy program) instead of in its fragment stage.
		bool DeferredLocalLights = true;
		bool Transparent = true;		// The Forward+ transparent sort and pass.
		// Two-phase Hi-Z occlusion culling of the main view's scene draws: last frame's visible set
		// is drawn first, its depth builds a hierarchical Z, and the rest is tested against it.
		// Needs DepthPrepass (the pyramid is built from its depth).
		bool Occlusion = true;
		// The main view's depth prepass: the nearest opaque depth first, so the opaque pass shades
		// each pixel once. Off: one geometry pass, cheaper when draws cost more than shading.
		bool DepthPrepass = true;
		// The main 3D view's sky after its opaque pass, only where no geometry is (off: a
		// full-screen sky first, under the scene). The pixels are the same either way.
		bool SkyAfterOpaque = true;
		bool EnvironmentUpdates = true; // Re-record the environment for feature overlays (clouds); off freezes it.

		// Effects.
		bool Particles = true;
		bool TemporalAntiAliasing = true; // Taa only (false: no anti-aliasing while Taa is chosen).
		AntiAliasingMode AntiAliasing = AntiAliasingMode::Taa;
		// Multisample anti-aliasing of the scene geometry: 1 (off), 2, 4, 8 or 16 samples, lowered
		// to the largest count the device supports at or below it (FrameRenderer::
		// GetSupportedMsaaSamples lists them; RenderStats::MsaaSamples is the count a frame used). The sky,
		// depth prepass and opaque pass draw multisampled and are resolved before the transparent
		// layers and every screen-space pass; works with any AntiAliasing mode, TAA on or off.
		// Alpha-masked materials use alpha to coverage. Memory: the seven opaque targets and
		// depth, times the sample count, on top of the single-sample ones.
		std::uint32_t MsaaSamples = 1;
		// Frames that keep colour alone (no screen-space effect reads normals or motion) draw the
		// multisampled colour in R11G11B10Float instead of RGBA16Float: half its bytes per sample
		// for less precision (no alpha, a 6-bit red/green and 5-bit blue mantissa). The resolve
		// still writes the RGBA16Float scene colour.
		bool CompactMultisampledColor = false;
		// Upscaling replaces Taa where the device has an upscaler (RenderStats::Upscaler says
		// what a frame used).
		UpscalingMode Upscaling = UpscalingMode::Off;
		FrameGenerationSettings FrameGeneration{};
		LowLatencyMode LowLatency = LowLatencyMode::Off;
		// Sharpening after an upscaler uses this instead of Sharpening (its output is already sharp).
		float UpscaledSharpening = 0.0f;
		// FXAA/SMAA smooth only geometric edges (depth steps, normal turns) and keep corners
		// square, so texture texel edges stay hard; false: every luma edge (classic).
		bool CrispAntiAliasing = true;
		float Sharpening = 0.25f;	  // Contrast-adaptive sharpening after anti-aliasing, 0..1 (0 = off); restores what TAA/FXAA soften.
		bool CinematicEffects = true; // Off: render features with IsCinematic() are skipped.

		// Blur of the finished frame (after post-processing, anti-aliasing and the
		// AfterPostProcess features, before the UI), for backdrops behind menus. A dual-filter
		// (Kawase) down/up chain in linear light, about 1 to 6 half-size levels.
		struct ScreenBlurSettings
		{
			// 0 = off (no passes, no cost) .. 1 = strongest (a radius of about 48 pixels at
			// 1080p, scaled with the frame height). Small values fade the blur in.
			float Strength = 0.0f;
			// 0 = the whole frame; else only inside Regions[0 .. RegionCount) (at most 4),
			// pixel rectangles { x0, y0, x1, y1 } in the frame's pixels (x1, y1 exclusive),
			// for blurring only behind UI panels. The chain still covers the whole frame.
			std::uint32_t RegionCount = 0;
			std::array<std::array<float, 4>, 4> Regions{};
			// Where the blur runs: unset = before any UI; L = after the UI items whose
			// UiDrawItem::Layer is <= L, so those layers are blurred with the scene and the
			// higher layers are drawn sharp over it. Applies even when no UI is drawn.
			std::optional<std::int32_t> AfterUiLayer;
		};

		ScreenBlurSettings Blur{};

		// Effects on the finished frame for edits and transitions, after the screen blur when it
		// runs before the UI (else before the UI): one pass, skipped when all are off.
		struct ScreenEffectSettings
		{
			float MotionBlur = 0.0f;							 // Directional streak length, pixels at 1080p (scaled with the height).
			float MotionBlurAngle = 0.0f;						 // Degrees: 0 = horizontal, 90 = vertical.
			float ZoomBlur = 0.0f;								 // Radial streaks 0..1, as a fraction of the way to ZoomCenter.
			std::array<float, 2> ZoomCenter{ 0.5f, 0.5f };		 // Normalized frame point, (0, 0) top left.
			float ChromaticAberration = 0.0f;					 // Red/blue split at the corners, fraction of the width (0..0.1).
			float Exposure = 0.0f;								 // Stops.
			float Flash = 0.0f;									 // 0..1 toward FlashColor (a screen blend).
			std::array<float, 3> FlashColor{ 1.0f, 1.0f, 1.0f }; // Linear RGB.
			float Fade = 0.0f;									 // 0..1 covered by FadeColor.
			std::array<float, 3> FadeColor{ 0.0f, 0.0f, 0.0f };
			float Vignette = 0.0f;		   // 0..1 darkening toward the corners.
			float Letterbox = 0.0f;		   // 0..1 of the black bars that frame LetterboxAspect.
			float PictureAspect = 0.0f;	   // The picture's own shape: black bars round it, letterbox included (0: the window's).
			float LetterboxAspect = 2.39f; // Width / height inside the bars (pillarbox when wider than the frame).
			// A deep glow: more, wider bloom in post-processing (not this pass).
			float Glow = 0.0f;			// 0..1.
			float GlowRadius = 0.5f;	// 0..1: bloom levels used.
			float GlowThreshold = 1.0f; // Bloom threshold while it is on (the lower of this and Post's).
			// A lens flare added in this pass: a core, a halo, a horizontal streak and ghosts
			// mirrored through the frame centre.
			float Flare = 0.0f;									 // 0..2 brightness.
			std::array<float, 2> FlareCenter{ 0.5f, 0.3f };		 // Normalized frame point.
			float FlareSize = 0.1f;								 // Core radius, fraction of the frame height.
			float FlareStreak = 1.0f;							 // 0..2: streak length.
			std::array<float, 3> FlareColor{ 1.0f, 0.8f, 0.6f }; // Linear RGB.

			bool Active() const
			{
				return MotionBlur > 0.0f || ZoomBlur > 0.0f || ChromaticAberration > 0.0f || Exposure != 0.0f || Flash > 0.0f ||
					Fade > 0.0f || Vignette > 0.0f || Letterbox > 0.0f || PictureAspect > 0.0f || Flare > 0.0f;
			}
		};

		ScreenEffectSettings Effects{};

		// A colour grade on the finished frame, in the screen effects pass (linear light,
		// display-referred: after tone mapping, so it shapes the picture the viewer sees).
		// Skipped when neutral (IsNeutral), and the pass is skipped when nothing else is on.
		struct ColorGradeSettings
		{
			std::array<float, 3> Lift{ 0.0f, 0.0f, 0.0f }; // Raises the blacks: c + lift * (1 - c).
			float LiftMaster = 0.0f;
			std::array<float, 3> Gamma{ 1.0f, 1.0f, 1.0f }; // Mid-tones: c^(1 / gamma); above 1 brightens.
			float GammaMaster = 1.0f;
			std::array<float, 3> Gain{ 1.0f, 1.0f, 1.0f }; // Multiplies.
			float GainMaster = 1.0f;
			float Temperature = 0.0f; // -100 (cool) .. 100 (warm).
			float Tint = 0.0f;		  // -100 (green) .. 100 (magenta).
			float Saturation = 1.0f;  // 0 = grey.
			float Vibrance = 0.0f;	  // Saturates muted colours more than saturated ones (-1..1).
			float Contrast = 1.0f;	  // Around Pivot: pivot * (c / pivot)^contrast.
			float Pivot = 0.18f;
			// Split toning: linear RGB added to the shadows, mid-tones and highlights (small
			// values such as 0.02 .. 0.06; weights by luminance).
			std::array<float, 3> ShadowTint{ 0.0f, 0.0f, 0.0f };
			std::array<float, 3> MidTint{ 0.0f, 0.0f, 0.0f };
			std::array<float, 3> HighlightTint{ 0.0f, 0.0f, 0.0f };
			// Highlight roll-off 0..1 (0 = off): values above 1 - Shoulder are compressed toward
			// white by their brightest channel (hue kept), so they never clip.
			float Shoulder = 0.0f;
			// A 3D LUT (ColorLut, ScreenGrade.h; display-encoded in and out) mixed in by LutBlend.
			std::shared_ptr<const ColorLut> Lut;
			float LutBlend = 0.0f;
			float Grain = 0.0f;			 // Film grain 0..1 (subtle at 0.1 .. 0.3).
			std::uint32_t GrainSeed = 0; // The grain pattern (change per frame for moving grain).
			float Sharpen = 0.0f;		 // Unsharp mask 0..1.
			// Retro console output (PS2-era): the frame is shown in blocks of this many pixels
			// (1 = off; ~2.2 at 1080p is a PS2's 512x448), CRT scanlines 0..1 darkening between
			// the block rows, and a reduced colour depth (levels per channel, 0 = off) with an
			// ordered 4x4 dither for the banding of the era.
			float RetroPixel = 1.0f;
			float Scanlines = 0.0f;
			std::uint32_t ColorLevels = 0;
			// A soft low-resolution picture, never blocky: the frame is rebuilt from a grid this
			// many pixels apart (box filtered, then bilinear upscaled), like a console image on a
			// TV. 1 = off; ~2.8 keeps an eighth of the pixels. Composite 0..1 smears colour
			// sideways and softens a little, like composite video.
			float Downscale = 1.0f;
			float Composite = 0.0f;
			// The tube itself. Crisp 0..1: how hard-edged Downscale's pixels are (0 soft, 1 square with
			// smooth edges; Scanlines then follow its lines as a beam that widens where it is bright).
			// PhosphorMask 0..1: the stripes of red, green and blue. Curve 0..1: the glass bulges.
			// DotCrawl 0..1: composite video's creeping dots and rainbows along colour edges.
			float Crisp = 0.0f;
			float PhosphorMask = 0.0f;
			float Curve = 0.0f;
			float DotCrawl = 0.0f;
			// ScanPitch: screen pixels to a scanline, over a picture that keeps all its detail
			// (Downscale 1); 0 = the picture's own lines.
			float ScanPitch = 0.0f;

			bool IsNeutral() const;
		};

		ColorGradeSettings Grade{};

		// Screen-space hit effects for this frame, drawn in the screen effects pass. A world
		// position is projected through the frame's camera (so it sticks to a spot); else
		// Screen is a normalized frame point, (0, 0) top left.
		struct ScreenShockwave
		{
			std::optional<std::array<float, 3>> World;
			std::array<float, 2> Screen{ 0.5f, 0.5f };
			float Radius = 0.2f;	 // Ring radius in frame heights.
			float Thickness = 0.05f; // Ring width in frame heights.
			float Strength = 1.0f;	 // Refraction 0..1 (1 = the ring pushes by its thickness).
		};

		// Additive streaks thrown from a point; every particle follows from Seed and Age, so
		// a frame is the same however it was reached.
		struct ScreenSparkBurst
		{
			std::optional<std::array<float, 3>> World;
			std::array<float, 2> Screen{ 0.5f, 0.5f };
			float Age = 0.0f;									 // Seconds since the burst.
			float Lifetime = 0.5f;								 // Seconds a spark lives (each varies by up to half).
			std::uint32_t Count = 24;							 // At most 128 per burst.
			float Speed = 0.9f;									 // Frame heights per second.
			float Gravity = 1.2f;								 // Frame heights per second squared, downward.
			float Direction = 90.0f;							 // Degrees, 90 = up the screen.
			float Spread = 360.0f;								 // Degrees around Direction.
			float Width = 2.0f;									 // Pixels at 1080p.
			std::array<float, 3> ColorStart{ 1.0f, 0.9f, 0.6f }; // Linear, at birth.
			std::array<float, 3> ColorEnd{ 1.0f, 0.35f, 0.05f }; // At death.
			float Strength = 1.0f;								 // Brightness.
			std::uint32_t Seed = 1;
		};

		struct ScreenFxSettings
		{
			std::vector<ScreenShockwave> Shockwaves; // At most 8 are drawn.
			std::vector<ScreenSparkBurst> Sparks;	 // At most 512 sparks in all are drawn.

			bool Active() const { return !Shockwaves.empty() || !Sparks.empty(); }
		};

		ScreenFxSettings Fx{};
		// Editing looks (glow, halation, film bloom, god rays, trails, pixel sorting, datamosh,
		// lens and curves) on the display-referred frame, before the screen effects: ScreenLooks.
		ScreenLookSettings Looks{};
		Swim::Render::TemporalSettings Temporal{};
		Swim::Render::MotionBlurSettings MotionBlur{};
		Swim::Render::SubframeSettings Subframes{};
		// Seconds particles advance this frame instead of FrameRenderInput::SimulationDeltaTime
		// (a replay passes the recording time that went by, so slow motion slows them too).
		std::optional<float> ParticleDeltaTime;
		Swim::Render::ScreenSpaceSettings ScreenSpace{};
		Swim::Render::PostProcessSettings Post{};

		// Bytes a StreamingBuffer uploads per frame (render features pass it to Import;
		// the console variable render_upload_budget_mb).
		std::uint64_t StreamingUploadBudget = 16ull << 20;

		// Command lists the frame graph may record at once on job workers (1: one list on the
		// render thread). Passes marked RenderGraphBuilder::ParallelRecording overlap; feature
		// DrawGeometry calls inside them may then run on several threads at once.
		std::uint32_t RecordingLists = 1;
		// Compute passes marked RenderGraphBuilder::AsyncCompute run on the device's compute queue
		// beside the graphics passes that touch none of their resources (toggle render.async-compute).
		// No effect without a separate compute queue.
		bool AsyncCompute = true;
		// Feature pipelines the main view needs first mid-game are made on a worker while its
		// draws skip a frame or two, instead of stalling the frame (captures still wait).
		bool DeferFeaturePipelines = true;
		// Recording time each extra list must have to be worth it (last frame's, per list).
		float RecordingListMilliseconds = 0.25f;
		// GPU pass timings (RenderStats::GpuPasses, GpuMilliseconds) on every Nth frame; the stats
		// keep the last sampled values in between. Timestamps between passes can stop the GPU
		// overlapping them, so 1 (every frame) is for profiling; 0 turns them off.
		std::uint32_t GpuTimingInterval = 8;

		// Overlays.
		bool Ui = true;
		Swim::Render::ForwardPlusDebugMode Debug = Swim::Render::ForwardPlusDebugMode::None;

		// Clamps every value into its valid range (keeps the renderer from throwing on a
		// slider pushed to an extreme).
		void Sanitize();
	};

	// One frame's diagnostics (the overlay and tests read them).
	struct RenderStats
	{
		std::uint64_t Frame = 0;
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		double CpuMilliseconds = 0.0; // Recording + submission.
		double GpuMilliseconds = 0.0; // Sum of pass timings (previous frame), 0 when unsupported.
		bool GpuTimingsAvailable = false;
		std::uint64_t GpuSamples = 0; // Counts fresh timing samples (GpuMilliseconds repeats between them).
		std::uint32_t Passes = 0;
		// The frame graph's barriers after coalescing, and the points that wait for them (the
		// scheduled passes with barriers before them, plus the final ones).
		std::uint32_t Barriers = 0;
		std::uint32_t BarrierPoints = 0;
		// The frame graph's compile cache: this frame reused a compiled shape (pass order,
		// barriers, aliasing) instead of compiling, and the totals since the renderer started.
		std::uint32_t RecordingLists = 1; // Command lists the frame graph was recorded into.
		std::uint32_t AsyncPasses = 0;	  // Passes the compute queue ran (RenderSettings::AsyncCompute).
		std::uint32_t AsyncRuns = 0;	  // Its submissions.
		std::uint32_t AsyncOverlapped = 0; // Graphics passes free to run beside them.
		// Forward+ opaque colour targets this frame wrote (ForwardPlusOutputs): 7 all, 4 colour to
		// normal, 1 colour alone (nothing later read the others).
		std::uint32_t ForwardTargets = 7;
		bool GraphCompileReused = false;
		std::uint64_t GraphCompileHits = 0;
		std::uint64_t GraphCompileMisses = 0;
		std::uint32_t RenderObjects = 0; // Live GPU Scene objects.
		std::uint32_t Materials = 0;
		std::uint32_t DirectionalLights = 0;
		std::uint32_t LocalLights = 0;
		std::uint32_t ShadowViews = 0;
		std::uint32_t ShadowViewsRendered = 0; // Shadow views re-rendered this frame (the rest reuse the cache).
		std::uint32_t ShadowCasters = 0;
		std::uint32_t ParticleEmitters = 0;
		std::uint32_t SkinnedInstances = 0;
		std::uint32_t UiQuads = 0;
		std::uint32_t PageSlots = 0;
		std::uint32_t ResidentMeshes = 0;
		std::uint64_t GeometryVertexBytes = 0; // Allocated in the geometry heap (every LOD of every resident mesh).
		std::uint64_t GeometryIndexBytes = 0;
		// Feature geometry pipelines still building on workers (their draws skip meanwhile). Stays
		// above zero only while new pipeline states keep appearing; never after warm-up.
		std::uint32_t PendingFeaturePipelines = 0;
		std::uint32_t ResidentTextures = 0;
		std::uint32_t PendingAssets = 0;
		bool Rendered3D = false; // False until the first mesh is GPU-resident.
		std::uint32_t ReflectionProbes = 0;		// Probes shading used this frame.
		std::uint32_t ReflectionProbeFaces = 0; // Probe cube faces captured this frame.
		std::uint32_t LiveViews = 0;			// Live view pictures drawn this frame (0 or 1).
		std::uint32_t PlanarReflections = 0;	// Planar reflections shading used this frame.
		std::uint32_t PlanarCaptures = 0;		// Planar captures rendered this frame.
		std::uint32_t PortalViews = 0;			// Views through portals rendered this frame.
		std::uint32_t PlanarCandidates = 0;		// Reflector faces considered (before culling and merging).
		bool Presented = false;
		std::uint64_t SkippedFrames = 0; // Minimized, out-of-date swapchain.
		std::uint32_t MsaaSamples = 1;	 // Samples the scene geometry used this frame (RenderSettings::MsaaSamples, as supported).
		bool SkyCubemap = false;		 // The sky background drew the FrameRenderer::SetSkyCubemap cube this frame.
		bool ScreenEffects = false;		 // The screen effects pass (RenderSettings::Effects) ran this frame.
		std::uint32_t BlurLevels = 0;	 // Screen blur (RenderSettings::Blur) half-size levels this frame, 0 = off.
		// The upscaler this frame used (RenderSettings::Upscaling), empty for none; the render
		// size it started from; frames presented per rendered one (frame generation, 1 = off).
		std::string Upscaler;
		std::array<std::uint32_t, 2> RenderSize{};
		std::uint32_t PresentedPerFrame = 1;
		std::string FrameGenerationError;
		// RenderSettings::Lighting: whether this frame was path traced, the ray tracing scene, and
		// why path tracing is off when it was asked for.
		bool PathTraced = false;
		bool PathTracingDenoised = false; // DLSS ray reconstruction denoised the traced frame.
		std::uint32_t RtInstances = 0;
		std::uint32_t RtGeometries = 0;
		std::uint32_t RtBuilds = 0;
		std::uint64_t RtBlasBytes = 0;
		std::uint64_t RtPoolBytes = 0;
		std::string PathTracingError;

		struct PassTiming
		{
			std::string Name;
			double Milliseconds = 0.0;
		};

		// The costliest passes of the previous measured frame, largest first.
		std::array<PassTiming, 8> TopPasses{};
		std::uint32_t TopPassCount = 0;
		// Every timed GPU pass of the previous frame, in execution order.
		std::vector<PassTiming> GpuPasses;
		// This frame's CPU time in Render by phase (waiting for the GPU, each graph section,
		// compile, record and submit, present), in order.
		std::vector<PassTiming> CpuPhases;
		// Inside "Record and submit": the executor's steps and each pass callback's CPU time.
		std::vector<PassTiming> RecordPhases;
		std::vector<PassTiming> RecordPasses;
		// CPU time of each render feature's PrepareGeometry ("<name>: geometry") and Record
		// ("<name>: record") this frame; these overlap the CpuPhases that contain them.
		std::vector<PassTiming> FeaturePhases;
	};

} // namespace Engine
