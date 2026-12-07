#pragma once

#include <cstdint>

namespace Swim::Render
{

	// What moves the blur: the velocity buffer (camera and object motion, skinned meshes
	// included), or the camera alone (every pixel reprojected as if the world stood still;
	// the first-person overlay stays sharp).
	// Objects: what moves in the world (cars, debris) streaks by its own motion, while the
	// camera's motion only adds CameraShare of its streak (a chase camera keeps the road sharp).
	enum class MotionBlurMode : std::uint8_t
	{
		Object,
		Camera,
		Objects,
	};

	// Per-pixel motion blur after TAA, in linear HDR (docs/PostProcess.md, "Motion blur").
	struct MotionBlurSettings
	{
		bool Enabled = false;
		MotionBlurMode Mode = MotionBlurMode::Object;
		// Seconds the shutter is open divided by the seconds between this rendered frame and the
		// previous one (the span the velocity buffer covers). Real time at 60 fps with a 180
		// degree shutter: 0.5. Replays compute it from their own clocks (Engine::ApplyMotionBlur).
		float Exposure = 0.5f;
		float Strength = 1.0f;		// Multiplies the streaks, 0..4.
		float MaxBlur = 64.0f;		// Longest streak in pixels at 1080p (scaled with the frame height), 2..256.
		std::uint32_t Samples = 12; // Taps per pixel, even, 4..32.
		float CameraShare = 0.25f;	// Objects mode: how much of the camera's own motion streaks, 0..1.

		bool Active() const { return Enabled && Exposure > 0.0f && Strength > 0.0f; }
	};

	// Sub-frame accumulation for final renders: the host renders Count frames at sub-frame
	// times across the shutter, Index 0..Count-1 in order, and the frame after the last one
	// holds their average (linear HDR, before exposure, bloom and tone mapping). Frames before
	// it show the running average. Count 1 is off.
	struct SubframeSettings
	{
		std::uint32_t Count = 1; // 1..64.
		std::uint32_t Index = 0;

		bool Active() const { return Count > 1; }
	};

} // namespace Swim::Render
