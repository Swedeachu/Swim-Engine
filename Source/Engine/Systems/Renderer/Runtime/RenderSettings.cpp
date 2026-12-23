#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Engine
{

	namespace
	{

		std::uint32_t PowerOfTwoFloor(std::uint32_t value)
		{
			std::uint32_t result = 1;

			while (result * 2 <= value)
			{
				result *= 2;
			}

			return result;
		}

	} // namespace

	bool RenderSettings::ColorGradeSettings::IsNeutral() const
	{
		const auto all = [](const std::array<float, 3>& v, float value)
		{
			return v[0] == value && v[1] == value && v[2] == value;
		};
		return all(Lift, 0.0f) && LiftMaster == 0.0f && all(Gamma, 1.0f) && GammaMaster == 1.0f && all(Gain, 1.0f) && GainMaster == 1.0f &&
			Temperature == 0.0f && Tint == 0.0f && Saturation == 1.0f && Vibrance == 0.0f && Contrast == 1.0f && all(ShadowTint, 0.0f) &&
			all(MidTint, 0.0f) && all(HighlightTint, 0.0f) && Shoulder == 0.0f && (LutBlend == 0.0f || !Lut) && Grain == 0.0f &&
			Sharpen == 0.0f && RetroPixel <= 1.0f && Scanlines == 0.0f && ColorLevels == 0 && Downscale <= 1.0f &&
			Composite == 0.0f && Crisp == 0.0f && PhosphorMask == 0.0f && Curve == 0.0f && DotCrawl == 0.0f && ScanPitch == 0.0f;
	}

	void RenderSettings::ResetEnvironment()
	{
		RenderSettings fresh;
		// Whether the fog is drawn by the surfaces or over the screen is how, not what.
		Ambient = fresh.Ambient;
		MinimumLight = fresh.MinimumLight;
		SurfaceFog = fresh.SurfaceFog;
		SurfaceFogIntoSky = fresh.SurfaceFogIntoSky;
		Rain = fresh.Rain;
		SkyBackground = fresh.SkyBackground;
		SkyCubemapIntensity = fresh.SkyCubemapIntensity;
		ClearColor = fresh.ClearColor;
		Sky = fresh.Sky;
		SkyBackgroundGround = fresh.SkyBackgroundGround;
		SkyClouds = fresh.SkyClouds;
		EnvironmentIntensity = fresh.EnvironmentIntensity;
		EnvironmentRotation = fresh.EnvironmentRotation;
		ScreenSpace.Fog = fresh.ScreenSpace.Fog;
		Post = fresh.Post;
		Effects = fresh.Effects;
		Grade = std::move(fresh.Grade);
	}

	void RenderSettings::Sanitize()
	{
		const auto clampFinite = [](float& value, float low, float high, float fallback)
		{
			value = std::isfinite(value) ? std::clamp(value, low, high) : fallback;
		};
		RecordingLists = std::clamp(RecordingLists, 1u, 16u);
		GpuTimingInterval = std::min(GpuTimingInterval, 1000u);
		clampFinite(RecordingListMilliseconds, 0.0f, 100.0f, 0.25f);
		clampFinite(Sharpening, 0.0f, 1.0f, 0.0f);
		clampFinite(UpscaledSharpening, 0.0f, 1.0f, 0.0f);
		FrameGeneration.Frames = std::clamp(FrameGeneration.Frames, 1u, 5u);
		clampFinite(FrameGeneration.TargetFps, 0.0f, 1000.0f, 0.0f);
		clampFinite(Blur.Strength, 0.0f, 1.0f, 0.0f);
		Blur.RegionCount = std::min<std::uint32_t>(Blur.RegionCount, static_cast<std::uint32_t>(Blur.Regions.size()));

		for (auto& region : Blur.Regions)
		{
			for (auto& edge : region)
			{
				clampFinite(edge, -1.0e7f, 1.0e7f, 0.0f);
			}
		}
		auto& blur = MotionBlur;
		clampFinite(blur.Exposure, 0.0f, 64.0f, 0.0f);
		clampFinite(blur.Strength, 0.0f, 4.0f, 0.0f);
		clampFinite(blur.MaxBlur, 2.0f, 256.0f, 64.0f);
		blur.Samples = std::clamp(blur.Samples + (blur.Samples & 1u), 4u, 32u);
		Subframes.Count = std::clamp(Subframes.Count, 1u, 64u);
		Subframes.Index = std::min(Subframes.Index, Subframes.Count - 1u);

		if (ParticleDeltaTime && !std::isfinite(*ParticleDeltaTime))
		{
			ParticleDeltaTime.reset();
		}

		auto& fx = Effects;
		clampFinite(fx.MotionBlur, 0.0f, 2000.0f, 0.0f);
		clampFinite(fx.MotionBlurAngle, -36000.0f, 36000.0f, 0.0f);
		clampFinite(fx.ZoomBlur, 0.0f, 1.0f, 0.0f);
		clampFinite(fx.ZoomCenter[0], -1.0f, 2.0f, 0.5f);
		clampFinite(fx.ZoomCenter[1], -1.0f, 2.0f, 0.5f);
		clampFinite(fx.ChromaticAberration, 0.0f, 0.1f, 0.0f);
		clampFinite(fx.Exposure, -16.0f, 16.0f, 0.0f);
		clampFinite(fx.Flash, 0.0f, 1.0f, 0.0f);
		clampFinite(fx.Fade, 0.0f, 1.0f, 0.0f);
		clampFinite(fx.Vignette, 0.0f, 1.0f, 0.0f);
		clampFinite(fx.Letterbox, 0.0f, 1.0f, 0.0f);
		clampFinite(fx.PictureAspect, 0.0f, 10.0f, 0.0f);
		clampFinite(fx.LetterboxAspect, 0.1f, 10.0f, 2.39f);
		clampFinite(fx.Glow, 0.0f, 1.0f, 0.0f);
		clampFinite(fx.GlowRadius, 0.0f, 1.0f, 0.5f);
		clampFinite(fx.GlowThreshold, 0.0f, 100.0f, 1.0f);
		clampFinite(fx.Flare, 0.0f, 2.0f, 0.0f);
		clampFinite(fx.FlareCenter[0], -1.0f, 2.0f, 0.5f);
		clampFinite(fx.FlareCenter[1], -1.0f, 2.0f, 0.3f);
		clampFinite(fx.FlareSize, 0.001f, 1.0f, 0.1f);
		clampFinite(fx.FlareStreak, 0.0f, 2.0f, 1.0f);

		for (float& c : fx.FlareColor)
		{
			clampFinite(c, 0.0f, 16.0f, 1.0f);
		}

		for (auto* color : { &fx.FlashColor, &fx.FadeColor })
		{
			for (auto& channel : *color)
			{
				clampFinite(channel, 0.0f, 1.0f, 0.0f);
			}
		}

		auto& g = Grade;

		for (int c = 0; c < 3; ++c)
		{
			clampFinite(g.Lift[c], -1.0f, 1.0f, 0.0f);
			clampFinite(g.Gamma[c], 0.05f, 10.0f, 1.0f);
			clampFinite(g.Gain[c], 0.0f, 16.0f, 1.0f);
			clampFinite(g.ShadowTint[c], -1.0f, 1.0f, 0.0f);
			clampFinite(g.MidTint[c], -1.0f, 1.0f, 0.0f);
			clampFinite(g.HighlightTint[c], -1.0f, 1.0f, 0.0f);
		}

		clampFinite(g.LiftMaster, -1.0f, 1.0f, 0.0f);
		clampFinite(g.GammaMaster, 0.05f, 10.0f, 1.0f);
		clampFinite(g.GainMaster, 0.0f, 16.0f, 1.0f);
		clampFinite(g.Temperature, -100.0f, 100.0f, 0.0f);
		clampFinite(g.Tint, -100.0f, 100.0f, 0.0f);
		clampFinite(g.Saturation, 0.0f, 4.0f, 1.0f);
		clampFinite(g.Vibrance, -1.0f, 1.0f, 0.0f);
		clampFinite(g.Contrast, 0.05f, 4.0f, 1.0f);
		clampFinite(g.Pivot, 0.01f, 1.0f, 0.18f);
		clampFinite(g.Shoulder, 0.0f, 1.0f, 0.0f);
		clampFinite(g.LutBlend, 0.0f, 1.0f, 0.0f);
		clampFinite(g.Grain, 0.0f, 1.0f, 0.0f);
		clampFinite(g.Sharpen, 0.0f, 1.0f, 0.0f);
		clampFinite(g.RetroPixel, 1.0f, 8.0f, 1.0f);
		clampFinite(g.Scanlines, 0.0f, 1.0f, 0.0f);
		clampFinite(g.Downscale, 1.0f, 8.0f, 1.0f);
		clampFinite(g.Composite, 0.0f, 1.0f, 0.0f);
		clampFinite(g.Crisp, 0.0f, 1.0f, 0.0f);
		clampFinite(g.PhosphorMask, 0.0f, 1.0f, 0.0f);
		clampFinite(g.Curve, 0.0f, 1.0f, 0.0f);
		clampFinite(g.DotCrawl, 0.0f, 1.0f, 0.0f);
		clampFinite(g.ScanPitch, 0.0f, 32.0f, 0.0f);
		g.ColorLevels = g.ColorLevels == 1u ? 0u : std::min(g.ColorLevels, 256u);

		{
			auto& pt = PathTracing;
			pt.MaxBounces = std::min(pt.MaxBounces, 8u);
			pt.SamplesPerPixel = std::clamp(pt.SamplesPerPixel, 1u, 16u);
			pt.LightCandidates = std::clamp(pt.LightCandidates, 1u, 64u);
			pt.MaxLightHistory = std::clamp(pt.MaxLightHistory, 1u, 64u);
			pt.MaxHistory = std::clamp(pt.MaxHistory, 1u, 4096u);
			pt.MaxHistoryMoving = std::clamp(pt.MaxHistoryMoving, 1u, pt.MaxHistory);
			clampFinite(pt.IndirectClamp, 0.0f, 1.0e6f, 24.0f);
			clampFinite(pt.SunAngularRadius, 0.0f, 0.2f, 0.00465f);
			clampFinite(pt.RayDistance, 1.0f, 1.0e6f, 4096.0f);
			clampFinite(pt.SkyIntensity, 0.0f, 100.0f, 1.0f);
			pt.BlasBuildsPerFrame = std::clamp(pt.BlasBuildsPerFrame, 1u, 4096u);
			pt.GeometryPoolBytes = std::clamp<std::uint64_t>(pt.GeometryPoolBytes, 16ull << 20, 4ull << 30);
			pt.MaxInstances = std::clamp(pt.MaxInstances, 1u, 1u << 24);
		}

		MsaaSamples = MsaaSamples >= 16 ? 16u : MsaaSamples >= 8 ? 8u : MsaaSamples >= 4 ? 4u : MsaaSamples >= 2 ? 2u : 1u;
		clampFinite(Sky.GroundFalloff, 1.0f, 256.0f, 2.0f);

		if (SkyBackgroundGround)
		{
			for (auto& channel : *SkyBackgroundGround)
			{
				clampFinite(channel, 0.0f, 1000.0f, 0.0f);
			}
		}

		for (auto& a : Ambient)
		{
			clampFinite(a, 0.0f, 100.0f, 0.0f);
		}

		clampFinite(SkyClouds.Cover, 0.0f, 1.0f, 0.0f);
		clampFinite(SkyClouds.Drift, -1.0e6f, 1.0e6f, 0.0f);
		clampFinite(SkyClouds.Seed, -1.0e4f, 1.0e4f, 0.0f);
		clampFinite(EnvironmentIntensity, 0.0f, 100.0f, 1.0f);
		clampFinite(EnvironmentRotation, -100.0f, 100.0f, 0.0f);
		clampFinite(EnvironmentRefreshSeconds, 0.0f, 3600.0f, 0.5f);
		EnvironmentResolution = std::clamp(PowerOfTwoFloor(std::max(EnvironmentResolution, 16u)), 16u, 1024u);
		ReflectionProbes.Resolution = std::clamp(PowerOfTwoFloor(std::max(ReflectionProbes.Resolution, 16u)), 16u, 512u);
		ReflectionProbes.MaxProbes = std::clamp(ReflectionProbes.MaxProbes, 1u, Swim::Render::MaxReflectionProbes);
		ReflectionProbes.FacesPerFrame = std::min(ReflectionProbes.FacesPerFrame, Swim::Render::MaxFacesPerFrame);
		ReflectionProbes.PrefilterSamples = std::clamp(ReflectionProbes.PrefilterSamples, 1u, 256u);
		ReflectionProbes.FiltersPerFrame = std::clamp(ReflectionProbes.FiltersPerFrame, 1u, Swim::Render::MaxReflectionProbes);
		clampFinite(ReflectionProbes.MoveThreshold, 0.0f, 100.0f, 0.05f);
		clampFinite(ReflectionProbes.MoverRange, 0.0f, 1000.0f, 15.0f);
		clampFinite(ReflectionProbes.CullDistance, 0.0f, 100000.0f, 100.0f);
		auto& planar = PlanarReflections;
		planar.MaxPlanes = std::clamp(planar.MaxPlanes, 1u, Swim::Render::MaxPlanarReflections);
		planar.AtlasResolution = std::clamp(PowerOfTwoFloor(std::max(planar.AtlasResolution, 64u)), 64u, 2048u);
		planar.MinResolution = std::clamp(planar.MinResolution, 8u, planar.AtlasResolution);
		planar.CapturesPerFrame = std::min(planar.CapturesPerFrame, Swim::Render::MaxPlanarReflections);
		clampFinite(planar.ResolutionScale, 0.05f, 4.0f, 1.0f);
		clampFinite(planar.MinScreenFraction, 0.0f, 1.0f, 0.03f);
		clampFinite(planar.SsrFallbackScreenFraction, planar.MinScreenFraction, 1.0f, 0.1f);
		planar.Supersample = std::clamp(planar.Supersample, 1u, 4u);
		planar.MaxRenderResolution = std::clamp(planar.MaxRenderResolution, planar.AtlasResolution, 4096u);
		clampFinite(planar.PlaneAngleTolerance, 0.0f, 0.5f, 0.035f);
		clampFinite(planar.PlaneDistanceTolerance, 0.0f, 10.0f, 0.05f);
		clampFinite(planar.MotionTolerance, 0.0f, 1000.0f, 0.25f);
		clampFinite(planar.MaxAgeSeconds, 0.0f, 3600.0f, 0.0f);
		clampFinite(planar.SphereMinCosine, 0.5f, 0.999f, 0.75f);
		clampFinite(planar.RoughnessFadeStart, 0.0f, 1.0f, 0.15f);
		clampFinite(planar.RoughnessFadeEnd, planar.RoughnessFadeStart, 1.0f, 0.35f);
		clampFinite(planar.PortalMargin, 0.0f, 2.0f, 0.1f);
		clampFinite(planar.CullDistance, 1.0f, 100000.0f, 150.0f);
		clampFinite(planar.MoverRange, 0.0f, 100000.0f, 25.0f);
		ClusterTileSize = std::clamp(ClusterTileSize, 8u, 256u);
		ClusterSlices = std::clamp(ClusterSlices, 1u, 64u);
		clampFinite(ClusterFar, 1.0f, 100000.0f, 200.0f);
		MaxLightsPerCluster = std::clamp(MaxLightsPerCluster, 1u, 1024u);
		Shadow.AtlasSize = std::clamp(PowerOfTwoFloor(std::max(Shadow.AtlasSize, 256u)), 256u, 8192u);
		Shadow.MinTile = std::clamp(PowerOfTwoFloor(std::max(Shadow.MinTile, 16u)), 16u, Shadow.AtlasSize);
		Shadow.CascadeResolution = std::clamp(PowerOfTwoFloor(std::max(Shadow.CascadeResolution, 64u)), 64u, Shadow.AtlasSize);
		Shadow.SpotResolution = std::clamp(PowerOfTwoFloor(std::max(Shadow.SpotResolution, 64u)), 64u, Shadow.AtlasSize);
		Shadow.PointResolution = std::clamp(PowerOfTwoFloor(std::max(Shadow.PointResolution, 64u)), 64u, Shadow.AtlasSize);
		Shadow.Cascades.Count = std::clamp(Shadow.Cascades.Count, 1u, 4u);
		clampFinite(Shadow.Cascades.MaxDistance, 1.0f, 10000.0f, 70.0f);
		clampFinite(Shadow.Cascades.SplitLambda, 0.0f, 1.0f, 0.8f);
		clampFinite(Shadow.CascadeBlend, 0.0f, 0.5f, 0.2f);
		Temporal.JitterPhases = std::min(Temporal.JitterPhases, Swim::Render::MaxJitterPhases);
		clampFinite(Temporal.Feedback, 0.01f, 1.0f, 0.1f);
		clampFinite(Temporal.ClipGamma, 0.25f, 8.0f, 1.25f);
		clampFinite(Temporal.ReactiveFeedback, 0.01f, 1.0f, 0.8f);
		clampFinite(Temporal.ReactiveClipGamma, 0.25f, 8.0f, 0.5f);
		clampFinite(Post.Exposure.Compensation, -10.0f, 10.0f, 0.0f);
		clampFinite(Post.Bloom.Intensity, 0.0f, 1.0f, 0.04f);
		clampFinite(Post.Bloom.Threshold, 0.0f, 100.0f, 1.0f);
		clampFinite(Post.Grading.Saturation, 0.0f, 4.0f, 1.0f);
		clampFinite(Post.Grading.Contrast, 0.05f, 4.0f, 1.0f);
		clampFinite(Post.Grading.Temperature, -100.0f, 100.0f, 0.0f);
		clampFinite(ScreenSpace.AmbientOcclusion.Radius, 0.01f, 10.0f, 0.5f);
		clampFinite(ScreenSpace.AmbientOcclusion.Power, 0.1f, 8.0f, 1.0f);
		clampFinite(ScreenSpace.Fog.Density, 0.0f, 10.0f, 0.02f);
		clampFinite(ScreenSpace.Fog.HeightFalloff, 0.0f, 10.0f, 0.1f);
		clampFinite(ScreenSpace.Fog.EndDistance, 0.0f, 1.0e6f, 1000.0f);
		clampFinite(ScreenSpace.Fog.Exponent, 0.01f, 64.0f, 3.0f);
		clampFinite(ScreenSpace.Fog.MaxOpacity, 0.0f, 1.0f, 1.0f);
	}

} // namespace Engine
