// Glow Burn: the highlights blaze up and bloom outward until the picture burns out towards
// white, the shots change inside the glare, and To's own highlights cool back down. Params:
// 0-2 glow colour (linear), 3 intensity, 4 threshold (brightness that starts to glow),
// 5 radius (fraction of the height).
#include "Transitions/TransitionCommon.slang"

static const int GlowTaps = 16;

float3 Transition(float2 uv, float p)
{
	const float3 tint = ParamColor(0);
	const float intensity = max(Param(3), 0.0);
	const float threshold = clamp(Param(4), 0.0, 0.95);
	const float env = pow(sin(p * TransitionPi), 1.5);
	const float mixTo = smoothstep(0.42, 0.58, p);
	const float radius = max(Param(5), 0.0) * (0.3 + 0.7 * env);
	const float jitter = TransitionJitter(uv);
	const float2 r = float2(radius / TransitionAspect(), radius);
	float3 glow = 0.0;

	for (int i = 0; i < GlowTaps; ++i)
	{
		const float2 q = TransitionMirror(uv + TransitionDisk(i, GlowTaps, jitter) * r);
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

		// The threshold drops as the burn grows, so more and more of the picture glows.
		const float t = threshold * (1.0 - 0.7 * env);
		const float l = TransitionLuminance(c);
		glow += c * (max(l - t, 0.0) / max(l, 1e-3));
	}

	glow /= float(GlowTaps);
	const float3 base = lerp(SampleFrom(uv), SampleTo(uv), mixTo);
	const float exposure = exp2(env * intensity * 1.6);
	const float3 color = base * exposure + glow * tint * env * intensity * 6.0;
	return TransitionRollOff(color, 0.65);
}
