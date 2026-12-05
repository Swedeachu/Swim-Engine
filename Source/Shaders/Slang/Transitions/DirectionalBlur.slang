// Directional Blur: the picture smears along one direction while it drifts a little that way;
// the shots change at the peak of the smear and To sharpens as it settles. Params: 0 angle
// (degrees), 1 blur length (fraction of the width), 2 drift.
#include "Transitions/TransitionCommon.slang"

static const int DirectionalTaps = 24;

float3 Transition(float2 uv, float p)
{
	const float angle = Param(0) * (TransitionPi / 180.0);
	const float2 dir = float2(cos(angle), sin(angle)) * float2(1.0, TransitionAspect());
	const float env = pow(sin(p * TransitionPi), 2.0);
	const float length = max(Param(1), 0.0) * env;
	const float mixTo = smoothstep(0.4, 0.6, p);
	// From drifts out along the direction and To drifts in behind it.
	const float2 drift = dir * max(Param(2), 0.0) * 0.06 * (smoothstep(0.0, 1.0, p) - 0.5) * 2.0;
	const float2 q0 = uv - drift;

	if (length * TransitionSize().x < 0.75)
	{
		return lerp(SampleFrom(TransitionMirror(q0)), SampleTo(TransitionMirror(q0)), mixTo);
	}

	const float jitter = TransitionJitter(uv);
	float3 sum = 0.0;
	float weights = 0.0;

	for (int i = 0; i < DirectionalTaps; ++i)
	{
		const float k = (float(i) + jitter) / float(DirectionalTaps) - 0.5;
		const float w = 1.0 - abs(k) * 1.2; // Tent: a smooth smear without hard ends.
		const float2 q = TransitionMirror(q0 + dir * k * length);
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

	return sum / weights;
}
