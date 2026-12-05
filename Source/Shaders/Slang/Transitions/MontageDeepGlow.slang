// Deep Glow Flash (montage): the highlights erupt into a deep, many-layered glow (tight,
// wide and very wide halos, richly coloured) that peaks on the cut and fades off To.
// Params: 0 intensity, 1 blur (glow size), 2 threshold, 3-5 glow tint (linear).
#include "Transitions/TransitionCommon.slang"

static const int DeepGlowTaps = 8;

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	const float size = max(Param(1), 0.05);
	const float3 tint = ParamColor(3);
	const bool to = p >= 0.5;
	// Builds into the cut, longer tail after it.
	const float env = p < 0.5 ? pow(saturate(p * 2.0), 3.0) : exp(-(p - 0.5) * 2.0 * 4.0);
	const float threshold = Param(2) * (1.0 - 0.6 * env);
	const float3 base = TransitionSample(uv, to);

	if (env * intensity < 1e-3)
	{
		return base;
	}

	const float jitter = TransitionJitter(uv);
	float3 glow = 0.0;

	// Three halos, each wider and fainter: together the long, deep falloff.
	[unroll]
	for (int layer = 0; layer < 3; ++layer)
	{
		const float radius = (layer == 0 ? 0.015 : (layer == 1 ? 0.05 : 0.14)) * size * (0.6 + 0.4 * env);
		const float weight = layer == 0 ? 1.0 : (layer == 1 ? 0.7 : 0.5);
		const float2 r = float2(radius / TransitionAspect(), radius);
		float3 sum = 0.0;

		for (int i = 0; i < DeepGlowTaps; ++i)
		{
			const float3 c = TransitionSample(TransitionMirror(uv + TransitionDisk(i, DeepGlowTaps, jitter + float(layer) * 0.37) * r), to);
			const float l = TransitionLuminance(c);
			sum += c * (max(l - threshold, 0.0) / max(l, 1e-3));
		}

		glow += sum / float(DeepGlowTaps) * weight;
	}

	// Richer colour in the glow: pushed towards its own hue and the tint.
	const float gl = TransitionLuminance(glow);
	glow = lerp(glow, glow * glow / max(gl, 1e-3), 0.4) * tint;
	const float3 color = base * (1.0 + env * intensity * 0.8) + glow * env * intensity * 5.0;
	return TransitionRollOff(color, 0.65);
}
