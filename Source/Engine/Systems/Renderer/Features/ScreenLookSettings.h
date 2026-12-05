#pragma once

#include "Engine/Systems/Renderer/Features/RenderMask.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{

	// Editing looks on the display-referred frame (RenderSettings::Looks), recorded by
	// ScreenLooks after tone mapping and before the display-referred render features, the
	// screen blur and the screen effects pass (so the colour grade, fades and bars come after
	// them). Values are display-referred: thresholds compare the frame's 0..1 brightness.
	// Everything off (Active() false) records nothing. Effects with a Mask apply only to the
	// pixels whose render mask layer is in the set (RenderMask.h).
	struct ScreenLookSettings
	{
		// A glow from the bright parts of the frame. Deep: a large, energy-preserving glow
		// summed over eight scales (half to 1/256 of the frame), the radius moving the weight
		// from the fine scales to the wide ones. Simple: one to five fine scales of equal
		// weight, a tighter halo (an S_Glow-style glow).
		struct GlowLook
		{
			float Amount = 0.0f;   // 0..4 (0 = off).
			bool Deep = true;	   // Deep (multi-scale, wide) or simple (tight).
			float Radius = 0.5f;   // 0..1.
			float Threshold = 0.6f; // 0..1 brightness where it starts.
			float Knee = 0.15f;	   // Soft threshold width.
			float Exposure = 0.0f; // Stops on the glow light (-4..4).
			std::array<float, 3> Tint{ 1.0f, 1.0f, 1.0f }; // Linear multiplier of the glow.
			float Saturation = 1.0f; // Of the glowing colours (0 = white glow, 2 = richer).
			std::uint32_t Mask = RenderMaskAll; // Layers that glow.
		};

		GlowLook Glow{};

		// Halation: red-orange light bleeding around highlights, as on film where light
		// scatters back off the film base through the red-sensitive layer.
		struct HalationLook
		{
			float Amount = 0.0f; // 0..2.
			float Threshold = 0.7f;
			float Radius = 0.35f; // 0..1.
			std::array<float, 3> Tint{ 1.0f, 0.3f, 0.08f };
		};

		HalationLook Halation{};

		// Film bloom (diffusion): a soft, wide haze of the whole frame screened over it,
		// strongest from the highlights, like a mist filter.
		struct FilmBloomLook
		{
			float Amount = 0.0f;	// 0..1.
			float Radius = 0.6f;	// 0..1.
			float Threshold = 0.35f; // Below this the haze fades out.
		};

		FilmBloomLook FilmBloom{};

		// Rays from a light through the gaps in the scene: a radial blur toward the light of
		// the sky and the bright far parts (depth decides what blocks).
		struct GodRaysLook
		{
			float Amount = 0.0f;			   // 0..2.
			bool FollowSun = true;			   // The procedural sky's sun; else Center.
			std::array<float, 2> Center{ 0.5f, 0.2f }; // Normalized frame point, (0, 0) top left.
			float Length = 0.6f;			   // 0..1 of the way to the light.
			float Threshold = 0.5f;			   // Brightness a source pixel must exceed.
			std::array<float, 3> Tint{ 1.0f, 0.9f, 0.75f };
			std::uint32_t Mask = RenderMaskBit(RenderMaskLayer::Sky); // Layers that emit rays.
		};

		GodRaysLook GodRays{};

		// Glowing lines along world-space paths (projectile flights, any moving node), tested
		// against the scene depth, added as light (so they glow with the glow above).
		struct Trail
		{
			std::vector<std::array<float, 3>> Points; // World positions, oldest first.
			std::array<float, 3> Color{ 1.0f, 0.6f, 0.2f }; // Linear, at the head.
			float Width = 3.0f;	  // Core width, pixels at 1080p.
			float Glow = 4.0f;	  // Halo width, times Width.
			float Intensity = 1.0f;
			float Fade = 1.0f;	  // 0: even along the trail; 1: fades out to the tail.
		};

		std::vector<Trail> Trails; // At most 1024 segments in all are drawn.

		// Pixel sorting: runs of pixels whose brightness is inside [Lower, Upper] along a
		// direction are replaced by their colours ordered dark to bright (an approximation:
		// a gradient through the run's darkest, average and brightest colours).
		struct PixelSortLook
		{
			float Amount = 0.0f; // 0..1 mix.
			float Lower = 0.35f;
			float Upper = 1.0f;
			float Angle = 90.0f;   // Degrees: 0 = left to right, 90 = down the frame.
			float Length = 0.25f;  // Longest run, fraction of the frame height.
			bool Reverse = false;  // Bright to dark.
			std::uint32_t Mask = RenderMaskAll;
		};

		PixelSortLook PixelSort{};

		// Datamosh: the previous picture is pushed along this frame's motion vectors instead of
		// being replaced, in blocks, like a video stream missing its key frames.
		struct DatamoshLook
		{
			float Amount = 0.0f;   // 0..1: how much of the old picture stays.
			float Block = 16.0f;   // Block size, pixels at 1080p.
			float Motion = 1.0f;   // Motion vector scale (above 1 smears harder).
			float Refresh = 0.05f; // 0..1 of the new frame leaking in each frame.
		};

		DatamoshLook Datamosh{};

		// The lens: radial distortion (barrel > 0, pincushion < 0) with optics compensation
		// (scaled so no frame edge is uncovered), an edge warp that stretches the borders
		// outward (keyed up during fast zooms), and chromatic aberration that grows toward
		// the edges.
		struct LensLook
		{
			float Distortion = 0.0f; // -0.3..1.
			bool Compensate = true;
			float EdgeWarp = 0.0f;	 // 0..1.
			float EdgeChromatic = 0.0f; // 0..0.05 colour split at the corners, fraction of the half diagonal.
			std::array<float, 2> Center{ 0.5f, 0.5f };
		};

		LensLook Lens{};

		// Contrast curves on the display encoding: levels (black and white points), an S curve
		// (or its inverse), per-channel midtone bends and a matte lift of the blacks.
		struct CurvesLook
		{
			float BlackPoint = 0.0f; // Input level mapped to black.
			float WhitePoint = 1.0f; // Input level mapped to white.
			float Contrast = 0.0f;	 // -1..1: S curve above 0.
			float Pivot = 0.5f;
			std::array<float, 3> Bend{ 0.0f, 0.0f, 0.0f }; // -1..1 per channel: raises (> 0) or lowers its midtones.
			float Matte = 0.0f; // 0..0.3: the darkest output level (faded blacks).
		};

		CurvesLook Curves{};

		bool GlowActive() const { return Glow.Amount > 0.0f; }

		bool CurvesActive() const
		{
			return Curves.BlackPoint != 0.0f || Curves.WhitePoint != 1.0f || Curves.Contrast != 0.0f || Curves.Bend[0] != 0.0f ||
				Curves.Bend[1] != 0.0f || Curves.Bend[2] != 0.0f || Curves.Matte != 0.0f;
		}

		bool LensActive() const { return Lens.Distortion != 0.0f || Lens.EdgeWarp > 0.0f || Lens.EdgeChromatic > 0.0f; }

		bool Active() const
		{
			return GlowActive() || Halation.Amount > 0.0f || FilmBloom.Amount > 0.0f || GodRays.Amount > 0.0f || !Trails.empty() ||
				PixelSort.Amount > 0.0f || Datamosh.Amount > 0.0f || LensActive() || CurvesActive();
		}
	};

} // namespace Engine
