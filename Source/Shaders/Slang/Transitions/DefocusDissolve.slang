// Defocus Dissolve: the lens racks out of focus (bright points open into soft discs, the frame
// breathes slightly), the shots change while it is blurred, and To racks back into focus.
// Params: 0 blur radius (fraction of the height), 1 bokeh (how much highlights bloom), 2 breathing.
#include "Transitions/TransitionCommon.slang"

static const int DefocusTaps = 24;

float3 Transition(float2 uv, float p)
{
	const float env = pow(sin(p * TransitionPi), 1.5);
	const float radius = max(Param(0), 0.0) * env;
	const float bokeh = max(Param(1), 0.0);
	const float mixTo = smoothstep(0.38, 0.62, p);
	const float2 q0 = 0.5 + (uv - 0.5) / (1.0 + max(Param(2), 0.0) * 0.04 * env);

	if (radius * TransitionSize().y < 0.75)
	{
		return lerp(SampleFrom(q0), SampleTo(q0), mixTo);
	}

	const float jitter = TransitionJitter(uv);
	const float2 r = float2(radius / TransitionAspect(), radius);
	float3 sum = 0.0;
	float weights = 0.0;

	for (int i = 0; i < DefocusTaps; ++i)
	{
		const float2 q = TransitionMirror(q0 + TransitionDisk(i, DefocusTaps, jitter) * r);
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

		// Brighter taps weigh more: highlights spread into discs, as through a real lens.
		const float w = 1.0 + bokeh * env * pow(TransitionLuminance(c), 2.0) * 8.0;
		sum += c * w;
		weights += w;
	}

	return sum / weights;
}
