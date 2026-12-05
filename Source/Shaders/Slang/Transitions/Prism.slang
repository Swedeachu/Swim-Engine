// Prism: the picture splits into a spectrum, each wavelength displaced a little further, so
// edges fan out into rainbows that peak on the cut and fold back together on To. Params:
// 0 amount (spread, fraction of the width), 1 angle (degrees; with radial off), 2 radial
// (spread out from the centre).
#include "Transitions/TransitionCommon.slang"

static const int PrismBands = 10;

// A smooth spectrum, red (0) to violet (1).
float3 PrismSpectrum(float t)
{
	const float3 c = saturate(1.0 - abs(t * 3.2 - float3(0.6, 1.6, 2.6)) / 1.1);
	return c * c * (3.0 - 2.0 * c);
}

float3 Transition(float2 uv, float p)
{
	const float env = pow(sin(p * TransitionPi), 2.0);
	const float amount = max(Param(0), 0.0) * env;
	const float mixTo = smoothstep(0.4, 0.6, p);
	const float angle = Param(1) * (TransitionPi / 180.0);
	float2 dir = float2(cos(angle), sin(angle) * TransitionAspect());

	if (Param(2) > 0.5)
	{
		dir = (uv - 0.5) * 2.0;
	}

	const float jitter = TransitionJitter(uv) / float(PrismBands);
	// A small zoom keeps the spread edges on the picture.
	const float2 q0 = 0.5 + (uv - 0.5) / (1.0 + amount);
	float3 sum = 0.0;
	float3 weights = 0.0;

	for (int i = 0; i < PrismBands; ++i)
	{
		const float t = (float(i) + 0.5) / float(PrismBands) + jitter - 0.5 / float(PrismBands);
		const float3 w = PrismSpectrum(t);
		const float2 q = TransitionMirror(q0 + dir * (t - 0.5) * amount);
		float3 c;

		if (mixTo <= 0.0)
		{
			c = SampleFrom(q);
		}
		else if (mixTo >= 1.0)
		{
			c = SampleTo(q);
		}
		else
		{
			c = lerp(SampleFrom(q), SampleTo(q), mixTo);
		}

		sum += c * w;
		weights += w;
	}

	// Normalised per channel: white stays white, only edges turn to rainbows.
	return sum / max(weights, 1e-4);
}
