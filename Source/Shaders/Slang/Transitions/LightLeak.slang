// Light Leak Flash: a burst of warm light leaks across the frame (soft drifting blobs and an
// overexposure that peaks at the middle) and hides the change from From to To. Params: 0-2
// colour (linear), 3 intensity, 4 drift direction (-1 left .. 1 right).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float3 tint = ParamColor(0);
	const float intensity = max(Param(3), 0.0);
	const float drift = clamp(Param(4), -1.0, 1.0);
	const float envelope = exp(-pow((p - 0.5) / 0.2, 2.0));

	// The pictures swap under the brightest part.
	const float mixTo = smoothstep(0.38, 0.62, p);
	float3 color = lerp(SampleFrom(uv), SampleTo(uv), mixTo);

	// Leak: large soft blobs drifting across, from the edge on the drift side.
	const float aspect = TransitionAspect();
	const float2 a = float2(uv.x * aspect, uv.y);
	const float travel = (p - 0.5) * 1.6 * drift;
	float leak = 0.0;

	for (int i = 0; i < 4; ++i)
	{
		const float fi = float(i);
		const float2 centre = float2((0.15 + 0.25 * fi + travel * (0.6 + 0.2 * fi)) * aspect,
			0.5 + 0.35 * sin(fi * 2.4 + p * 2.0));
		const float radius = 0.35 + 0.15 * sin(fi * 1.7);
		const float d = length(a - centre) / radius;
		leak += exp(-d * d * 2.0) * (0.6 + 0.4 * TransitionNoise(a * 3.0 + fi * 11.0 + p * 2.0));
	}

	// Side burn: the edge the light comes from glows.
	const float side = drift >= 0.0 ? 1.0 - uv.x : uv.x;
	leak += 0.6 * pow(saturate(side * 1.2), 3.0) * (0.7 + 0.3 * TransitionNoise(float2(uv.y * 4.0, p * 3.0)));

	// Hotter (yellow-white) where it is strongest.
	const float3 hot = lerp(tint, float3(1.0, 0.95, 0.85), saturate(leak * 0.5));
	color = color * (1.0 + envelope * intensity * 0.7) + hot * leak * envelope * intensity;

	// Roll the highlights off instead of clipping.
	const float peak = max(max(color.r, color.g), color.b);
	return peak > 0.8 ? color * ((0.8 + (peak - 0.8) / (1.0 + (peak - 0.8) / 0.2)) / peak) : color;
}
