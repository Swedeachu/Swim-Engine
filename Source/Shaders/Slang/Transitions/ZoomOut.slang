// Zoom Out Blur: From pulls away from the camera into a mirrored field with a radial blur, and
// To lands from too close, decelerating as it settles; the opposite of the zoom punch. Params:
// 0 zoom (how far each side travels), 1 blur, 2-3 centre (uv), 4 flash.
#include "Transitions/TransitionCommon.slang"

static const int ZoomOutTaps = 24;

float3 ZoomOutSample(float2 uv, float2 centre, float scale, bool to)
{
	const float2 q = TransitionMirror(centre + (uv - centre) / scale);
	return to ? SampleTo(q) : SampleFrom(q);
}

float3 Transition(float2 uv, float p)
{
	const float zoom = max(Param(0), 0.0);
	const float2 centre = float2(Param(2), Param(3));
	const bool to = p >= 0.5;
	// From: 1 -> 1 / (1 + zoom), accelerating; To: 1 + zoom -> 1, decelerating.
	const float x = to ? (p - 0.5) * 2.0 : p * 2.0;
	const float ease = to ? TransitionEaseOutExpo(x) : TransitionEaseInExpo(x);
	const float scale = to ? lerp(1.0 + zoom, 1.0, ease) : lerp(1.0, 1.0 / (1.0 + zoom), ease);
	const float streak = min(TransitionPanSpeed(p) * zoom * 0.12 * max(Param(1), 0.0), 0.6);
	float3 color = 0.0;

	if (streak < 1e-3)
	{
		color = ZoomOutSample(uv, centre, scale, to);
	}
	else
	{
		const float jitter = TransitionJitter(uv);

		for (int i = 0; i < ZoomOutTaps; ++i)
		{
			const float k = (float(i) + jitter) / float(ZoomOutTaps) - 0.5;
			color += ZoomOutSample(uv, centre, scale * (1.0 + k * streak), to);
		}

		color /= float(ZoomOutTaps);
	}

	const float flash = saturate(Param(4)) * exp(-abs(p - 0.5) * 18.0);
	return color + flash * (1.0 - color * 0.5);
}
