// RGB Shift: the red, green and blue channels tear apart along one direction, each smeared
// along its own path, with slices of the picture jittering; the shots cut inside the tear
// and the channels snap back together on To. Params: 0 amount (fraction of the width),
// 1 angle (degrees), 2 smear, 3 slice jitter.
#include "Transitions/TransitionCommon.slang"

static const int ShiftTaps = 8;

float3 Transition(float2 uv, float p)
{
	const float env = pow(sin(p * TransitionPi), 2.0);
	const float angle = Param(1) * (TransitionPi / 180.0);
	const float2 dir = float2(cos(angle), sin(angle) * TransitionAspect()) * max(Param(0), 0.0) * env;
	const float smear = saturate(Param(2));
	// Slices: horizontal bands, re-rolled 30 times a second, a few pushed sideways.
	const uint step = uint(TransitionTime() * 30.0) * 7919u + uint(p * 24.0);
	const float band = floor(uv.y * lerp(12.0, 40.0, TransitionHash(step, 5u)));
	const float roll = TransitionHash(uint(band) + 17u, step);
	const float shove = roll < 0.25 * env ? (TransitionHash(uint(band) + 91u, step) - 0.5) * 0.12 * saturate(Param(3)) * env : 0.0;
	// The cut flickers once or twice on a few slices before it lands.
	const bool to = (p >= 0.5) != (roll < 0.12 * env && abs(p - 0.5) < 0.08);
	const float2 q = uv + float2(shove, 0.0);
	const float jitter = TransitionJitter(uv);
	float3 color;

	[unroll]
	for (int c = 0; c < 3; ++c)
	{
		const float k = float(c) - 1.0; // Red one way, blue the other, green in between.
		const float2 offset = dir * (k == 0.0 ? 0.15 : k);
		float sum = 0.0;

		for (int i = 0; i < ShiftTaps; ++i)
		{
			// The smear spreads each channel from its shifted place back towards the centre.
			const float t = 1.0 - smear * (float(i) + jitter) / float(ShiftTaps);
			sum += TransitionSample(TransitionMirror(q + offset * t), to)[c];
		}

		color[c] = sum / float(ShiftTaps);
	}

	return color;
}
