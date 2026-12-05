// Blur Flicker (montage): the picture blurs out with the exposure flickering like a failing
// lens, dissolves to To inside the blur, and resolves as the flicker dies. Params:
// 0 intensity (flicker), 1 blur (radius).
#include "Transitions/TransitionCommon.slang"

static const int BlurFlickerTaps = 16;

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	const float env = pow(sin(p * TransitionPi), 1.5);
	const float radius = max(Param(1), 0.0) * 0.022 * env;
	const float mixTo = smoothstep(0.35, 0.65, p);
	const float jitter = TransitionJitter(uv);
	const float2 r = float2(radius / TransitionAspect(), radius);
	const int taps = radius * TransitionSize().y < 0.75 ? 1 : BlurFlickerTaps;
	float3 sum = 0.0;

	for (int i = 0; i < taps; ++i)
	{
		const float2 q = taps == 1 ? uv : TransitionMirror(uv + TransitionDisk(i, taps, jitter) * r);

		if (mixTo <= 0.0)
		{
			sum += SampleFrom(q);
		}
		else if (mixTo >= 1.0)
		{
			sum += SampleTo(q);
		}
		else
		{
			sum += lerp(SampleFrom(q), SampleTo(q), mixTo);
		}
	}

	float3 color = sum / float(taps);
	// Flicker: a new exposure each frame (24 a second, and per step of progress when paused).
	const uint frame = uint(TransitionTime() * 24.0) * 7919u + uint(p * 30.0);
	const float f = TransitionHash(frame, 3u);
	const float exposure = 1.0 + intensity * env * (f * 1.1 - 0.4);
	// A soft lens vignette that pumps with it.
	const float v = 1.0 - intensity * env * 0.25 * smoothstep(0.3, 0.9, length(TransitionSquare(uv)) / (0.5 * TransitionAspect()));
	color *= max(exposure, 0.0) * v;
	return TransitionRollOff(color, 0.8);
}
