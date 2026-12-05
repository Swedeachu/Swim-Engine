// Blinds: the frame is cut into slats that open one after another, each wiping across to
// To with a soft shadow at its edge, like venetian blinds turning. Params: 0 slats,
// 1 angle (degrees, 0: vertical slats wiping left to right), 2 stagger, 3 softness (fraction
// of a slat), 4 shadow.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float count = max(round(Param(0)), 1.0);
	const float angle = Param(1) * (TransitionPi / 180.0);
	const float stagger = clamp(Param(2), 0.0, 0.9);
	const float2 dir = float2(cos(angle), sin(angle));
	const float extent = 0.5 * (abs(dir.x) * TransitionAspect() + abs(dir.y));
	// Position across the slats, 0..count along the wipe direction.
	const float along = (dot(TransitionSquare(uv), dir) / extent * 0.5 + 0.5) * count;
	const float slat = floor(along);
	const float f = along - slat;
	const float width = extent * 2.0 / count; // A slat's width in uv-height units.
	const float delay = (slat / max(count - 1.0, 1.0)) * stagger;
	const float local = TransitionEaseInOut(saturate((p - delay) / (1.0 - stagger)));
	const float soft = clamp(Param(3), 0.0, 1.0) * width;
	// The wiping edge travels a little past both ends of the slat so the feather clears.
	const float edge = lerp(-soft, 1.0 + soft / width, local) * width;
	const float d = f * width - edge;
	const float a = TransitionCoverage(d, soft);
	const float shadow = saturate(Param(4)) * exp(-max(d, 0.0) / (width * 0.15)) * (1.0 - a) * sin(local * TransitionPi);
	return lerp(SampleFrom(uv) * (1.0 - shadow * 0.6), SampleTo(uv), a);
}
