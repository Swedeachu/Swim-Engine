// Lens Warp: the picture bulges towards the camera as if through a strong fisheye (the edges
// stay put, colour fringes open at the rim), the shots change at the height of the bulge and
// To relaxes back flat. Params: 0 strength, 1 chromatic fringe, 2 vignette.
#include "Transitions/TransitionCommon.slang"

float2 LensWarpUv(float2 s, float rmax, float k)
{
	// Barrel: the centre is magnified by 1 / (1 - k), the corners stay where they are.
	const float r = saturate(length(s) / rmax);
	return TransitionMirror(TransitionFromSquare(s * lerp(1.0, r * (2.0 - r), k)));
}

float3 Transition(float2 uv, float p)
{
	const float env = smoothstep(0.0, 1.0, sin(p * TransitionPi));
	const float k = min(max(Param(0), 0.0) * 0.8, 0.95) * env;
	const float fringe = max(Param(1), 0.0) * 0.08;
	const float mixTo = smoothstep(0.42, 0.58, p);
	const float2 s = TransitionSquare(uv);
	const float rmax = length(float2(TransitionAspect(), 1.0)) * 0.5;
	float3 color;

	[unroll]
	for (int c = 0; c < 3; ++c)
	{
		const float2 q = LensWarpUv(s, rmax, k * (1.0 + (float(c) - 1.0) * fringe));
		float3 v;

		if (mixTo <= 0.0)
		{
			v = SampleFrom(q);
		}
		else if (mixTo >= 1.0)
		{
			v = SampleTo(q);
		}
		else
		{
			v = lerp(SampleFrom(q), SampleTo(q), mixTo);
		}

		color[c] = v[c];
	}

	const float r = length(s) / rmax;
	return color * (1.0 - max(Param(2), 0.0) * env * smoothstep(0.4, 1.1, r) * 0.6);
}
