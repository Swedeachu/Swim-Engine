// Cross Zoom: one continuous push into the frame: From zooms in and blurs, To is already
// zooming in underneath, and the two cross-dissolve at the fastest point with a lift of
// exposure. Params: 0 zoom (total travel), 1 blur, 2-3 centre (uv), 4 exposure lift.
#include "Transitions/TransitionCommon.slang"

static const int CrossZoomTaps = 16;

float3 Transition(float2 uv, float p)
{
	const float travel = log2(1.0 + max(Param(0), 0.0));
	const float2 centre = float2(Param(2), Param(3));
	const float s = TransitionEaseInOut(p);
	const float speed = (TransitionEaseInOut(p + 0.01) - TransitionEaseInOut(p - 0.01)) / 0.02;
	// Scales (both grow at the same rate): From 1 -> 1 + zoom, To 1 / (1 + zoom) -> 1.
	const float fromScale = exp2(travel * s);
	const float toScale = exp2(travel * (s - 1.0));
	const float mixTo = smoothstep(0.3, 0.7, p);
	const float streak = min(speed * travel * 0.18 * max(Param(1), 0.0), 0.8);
	const float jitter = TransitionJitter(uv);
	const int taps = streak * length(uv - centre) * TransitionSize().y < 0.75 ? 1 : CrossZoomTaps;
	float3 from = 0.0;
	float3 to = 0.0;

	for (int i = 0; i < taps; ++i)
	{
		const float k = taps == 1 ? 0.0 : (float(i) + jitter) / float(taps) - 0.5;
		const float stretch = exp2(k * streak);

		if (mixTo < 1.0)
		{
			from += SampleFrom(TransitionMirror(centre + (uv - centre) / (fromScale * stretch)));
		}

		if (mixTo > 0.0)
		{
			to += SampleTo(TransitionMirror(centre + (uv - centre) / (toScale * stretch)));
		}
	}

	const float3 color = lerp(from, to, mixTo) / float(taps);
	const float lift = max(Param(4), 0.0) * exp(-pow((p - 0.5) / 0.18, 2.0));
	return TransitionRollOff(color * (1.0 + lift), 0.8);
}
