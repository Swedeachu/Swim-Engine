// Parallax Slide: To slides in over From like a layer nearer the camera, casting a soft
// shadow, while From drifts the same way more slowly and dims as it recedes; both carry
// motion blur. Params: 0 angle (degrees, 0: To enters from the right), 1 parallax (how far
// From moves, relative to To), 2 shadow, 3 blur, 4 dim.
#include "Transitions/TransitionCommon.slang"

static const int ParallaxTaps = 12;

float3 Transition(float2 uv, float p)
{
	const float angle = Param(0) * (TransitionPi / 180.0);
	const float2 d = float2(cos(angle) / TransitionAspect(), sin(angle));
	const float2 offset = d / max(max(abs(d.x), abs(d.y)), 1e-4);
	const float parallax = saturate(Param(1));
	// Quick out of rest, long soft landing.
	const float t = 1.0 - pow(1.0 - TransitionEaseInOut(saturate(p * 1.1)), 1.6);
	const float t2 = 1.0 - pow(1.0 - TransitionEaseInOut(saturate(p * 1.1 + 0.01)), 1.6);
	const float speed = (t2 - t) / 0.01;
	const float streak = speed * 0.03 * max(Param(3), 0.0);
	const float shadowAmount = saturate(Param(2));
	const float dim = saturate(Param(4)) * 0.5 * t;
	const int taps = streak * length(offset * TransitionSize()) < 0.75 ? 1 : ParallaxTaps;
	const float jitter = TransitionJitter(uv);
	float3 sum = 0.0;

	for (int i = 0; i < taps; ++i)
	{
		const float k = taps == 1 ? 0.0 : (float(i) + jitter) / float(taps) - 0.5;
		const float tk = t + k * streak;
		// To: one frame along the offset at rest, in place at tk = 1.
		const float2 qTo = uv - offset * (1.0 - tk);
		const float along = dot(qTo - 0.5, offset) / dot(offset, offset); // > -0.5 inside To.
		const float gapPx = (along + 0.5) * length(offset * float2(TransitionAspect(), 1.0));
		const float cover = TransitionCoverage(-gapPx, 0.0);
		float3 c = 0.0;

		if (cover < 1.0)
		{
			const float2 qFrom = TransitionMirror(uv + offset * tk * parallax);
			const float shadow = shadowAmount * 0.65 * exp(-max(-gapPx, 0.0) / 0.05) * sin(saturate(tk) * TransitionPi);
			c += SampleFrom(qFrom) * (1.0 - dim) * (1.0 - shadow) * (1.0 - cover);
		}

		if (cover > 0.0)
		{
			c += SampleTo(TransitionMirror(qTo)) * cover;
		}

		sum += c;
	}

	return sum / float(taps);
}
