// Turbulent Displace (montage): the picture boils with turbulent displacement (or rolls in
// waves) that peaks on the cut, smeared along its flow, and To calms out of it. Params:
// 0 intensity, 1 blur (smear along the flow), 2 scale (eddies across the height), 3 waves.
#include "Transitions/TransitionCommon.slang"

static const int TurbulentTaps = 8;

float2 TurbulentFlow(float2 s, float time, bool waves)
{
	if (waves)
	{
		return float2(sin(s.y * 6.0 + time * 5.0) + 0.5 * sin(s.y * 13.0 - time * 7.0), 0.4 * sin(s.x * 5.0 + time * 4.0));
	}

	const float2 w = float2(TransitionFbm(s + float2(0.0, time), 3), TransitionFbm(s + float2(5.2, 1.3 - time), 3));
	return float2(TransitionFbm(s + 3.0 * w + float2(1.7, 9.2), 3), TransitionFbm(s + 3.0 * w + float2(8.3, 2.8), 3)) * 2.0 - 1.0;
}

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	const float scale = max(Param(2), 0.2);
	const bool waves = Param(3) > 0.5;
	const float env = pow(sin(p * TransitionPi), 1.5);
	const float time = TransitionTime() * 0.7 + p;
	const float2 flow = TurbulentFlow(TransitionSquare(uv) * scale, time, waves);
	const float2 d = flow * 0.05 * intensity * env / float2(TransitionAspect(), 1.0);
	const float mixTo = smoothstep(0.42, 0.58, p);
	const float smear = max(Param(1), 0.0) * 0.8 * env;
	const int taps = smear * length(d * TransitionSize()) < 0.75 ? 1 : TurbulentTaps;
	const float jitter = TransitionJitter(uv);
	float3 sum = 0.0;

	for (int i = 0; i < taps; ++i)
	{
		const float k = taps == 1 ? 0.0 : (float(i) + jitter) / float(taps) - 0.5;
		const float2 q = TransitionMirror(uv + d * (1.0 + k * smear));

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

	return sum / float(taps);
}
