#pragma once

#include "Engine/Systems/Replay/ReplayTypes.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Swim::Replay
{

	struct EditHit;

	// A position between two recorded frames (from at times[1], to at times[2], alpha the
	// fraction between them) on a C1 curve through the frames on either side (before at
	// times[0], after at times[3]; null or a NaN time where there is none). Each axis is a
	// monotone cubic (Steffen 1990): it never overshoots a recorded position, stops where the
	// recording stops, and with no neighbours it is the straight line.
	Vec3 SmoothPosition(
		const Vec3* before, const Vec3& from, const Vec3& to, const Vec3* after, const std::array<double, 4>& times, float alpha);

	// Recording seconds per sequence second at a resolved clip (its speed, freeze and time
	// remap): 1 plays as recorded, 0.05 is 20x slow motion, 0 holds still. Speeds of nesting
	// clips are not included.
	double RecordingRate(const EditHit& hit);

	// One render of a final frame with sub-frame accumulation.
	struct ShutterSample
	{
		double Time = 0.0;	   // Sequence seconds to render.
		float Exposure = 0.0f; // RenderSettings::MotionBlur::Exposure for that render.
	};

	// The Count renders of the output frame at frameTime (sequence seconds) for a shutter of
	// shutterAngle degrees (360: the whole frame interval), centred on frameTime and evenly
	// spread over the open shutter. Each sample's Exposure makes the per-pixel blur cover its
	// own slice of the shutter, so the samples join into one streak: the slice over the time
	// since the render before it (previous: the time rendered last; NaN: the spacing of the
	// samples). Count 0 is taken as 1.
	std::vector<ShutterSample> ShutterSamples(double frameTime, double frameRate, float shutterAngle, std::uint32_t count, double previous);

} // namespace Swim::Replay
