// Stretch: From is pulled out from its centre along one axis (the middle stretching most, the
// edges held), smearing with motion blur until it streaks; To arrives stretched the same way
// and snaps back into shape. Params: 0 angle (degrees, 0: horizontal), 1 amount, 2 blur.
#include "Transitions/TransitionCommon.slang"

static const int StretchTaps = 20;

// The warp: along the axis, a coordinate u in -1..1 of the frame maps to sign(u)|u|^g, so
// the centre is magnified by the stretch and the edges stay put.
float3 StretchSample(float2 s, float2 axis, float extent, float g, bool to)
{
	const float along = dot(s, axis);
	const float u = clamp(along / extent, -1.0, 1.0);
	const float warped = sign(u) * pow(abs(u), g) * extent;
	const float2 q = TransitionFromSquare(s + axis * (warped - along));
	return to ? SampleTo(TransitionMirror(q)) : SampleFrom(TransitionMirror(q));
}

float3 Transition(float2 uv, float p)
{
	const float angle = Param(0) * (TransitionPi / 180.0);
	const float2 axis = float2(cos(angle), sin(angle));
	const float extent = 0.5 * (abs(axis.x) * TransitionAspect() + abs(axis.y));
	const float amount = max(Param(1), 0.0);
	const bool to = p >= 0.5;
	const float x = to ? (p - 0.5) * 2.0 : p * 2.0;
	// Strength of the stretch: accelerating out of From, decelerating into To.
	const float e = to ? 1.0 - TransitionEaseOutExpo(x) : TransitionEaseInExpo(x);
	const float g = 1.0 + amount * e * 4.0;
	const float speed = TransitionPanSpeed(p);
	const float streak = min(speed * amount * 0.5 * max(Param(2), 0.0), 3.0);
	const float2 s = TransitionSquare(uv);

	if (streak < 1e-3)
	{
		return StretchSample(s, axis, extent, g, to);
	}

	float3 sum = 0.0;
	const float jitter = TransitionJitter(uv);

	for (int i = 0; i < StretchTaps; ++i)
	{
		const float k = (float(i) + jitter) / float(StretchTaps) - 0.5;
		sum += StretchSample(s, axis, extent, max(g + k * streak, 1.0), to);
	}

	return sum / float(StretchTaps);
}
