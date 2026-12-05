// Whip Pan: a fast camera pan from From onto To, the two frames side by side along the pan,
// streaked by motion blur that follows the pan's speed (slow out of rest, a blur at the
// middle, settling on To). Params: 0 angle (degrees, 0 pans right: the picture moves left),
// 1 blur (times the natural streak), 2 bounce (0..1: a slight overshoot as it lands).
#include "Transitions/TransitionCommon.slang"

static const int WhipTaps = 32;

// The pan at offset t (0: From in place, 1: To in place, To sitting one frame along offset):
// the frame nearer uv (edges mirror, so diagonal pans never show black).
float3 WhipSample(float2 uv, float2 offset, float t)
{
	const float2 q = uv + offset * t;

	if (dot(q - 0.5, offset) < 0.5 * dot(offset, offset))
	{
		return SampleFrom(TransitionMirror(q));
	}

	return SampleTo(TransitionMirror(q - offset));
}

float3 Transition(float2 uv, float p)
{
	const float angle = Param(0) * (TransitionPi / 180.0);
	// One frame along the pan direction (in uv units, aspect-corrected).
	const float2 d = float2(cos(angle) / TransitionAspect(), sin(angle));
	const float2 offset = d / max(max(abs(d.x), abs(d.y)), 1e-4);
	float t = TransitionPanCurve(p);
	t += saturate(Param(2)) * 0.04 * sin(saturate((p - 0.5) * 2.0) * TransitionPi) * (p > 0.5 ? 1.0 : 0.0);
	// Streak: the distance panned over about a 1/30 s shutter of a 0.4 s whip.
	const float streak = TransitionPanSpeed(p) * 0.09 * max(Param(1), 0.0);

	if (streak * length(offset * TransitionSize()) < 0.75)
	{
		return WhipSample(uv, offset, t);
	}

	float3 sum = 0.0;
	const float jitter = FeatureGradientNoise(uv * TransitionSize(), Transitions.Size.z);

	for (int i = 0; i < WhipTaps; ++i)
	{
		const float k = (float(i) + jitter) / float(WhipTaps) - 0.5;
		sum += WhipSample(uv, offset, t + k * streak);
	}

	return sum / float(WhipTaps);
}
