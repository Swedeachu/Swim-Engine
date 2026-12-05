#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Replay/ReplaySequence.h"

namespace Engine
{

	// The clocks behind one rendered frame of an edit.
	struct MotionBlurTiming
	{
		double FrameRate = 60.0; // The sequence's frames per second (the shutter angle's frame).
		// Sequence seconds since the previously rendered frame: the span the velocity buffer
		// covers (EditView time now minus then). 0 (paused, the first frame): one frame.
		double Span = 0.0;
		// Final renders with sub-frames: the sequence seconds this render's slice of the shutter
		// lasts (ShutterSamples). 0: the whole shutter.
		double Slice = 0.0;
		double Speed = 1.0; // EditView::Speed.
	};

	// The exposure RenderSettings::MotionBlur needs: the shutter's open time over Span, times
	// SpeedOverride / Speed when an override is set (the velocity already carries the remap's
	// speed, so without one fast ramps streak and slow motion stays sharp).
	float MotionBlurExposure(const Swim::Replay::VelocityBlurState& blur, const MotionBlurTiming& timing);

	// Sets RenderSettings::MotionBlur from an edit's state (off when Amount is 0).
	void ApplyMotionBlur(const Swim::Replay::VelocityBlurState& blur, const MotionBlurTiming& timing, RenderSettings& settings);

} // namespace Engine
