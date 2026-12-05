// Flare Sweep: a lens flare crosses the frame (a hot source with a long anamorphic streak, a
// soft band of light and faint ghosts), and To is revealed in its wake. Params: 0-2 colour
// (linear), 3 intensity, 4 angle (degrees, 0: sweeps left to right), 5 band width.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float3 tint = ParamColor(0);
	const float intensity = max(Param(3), 0.0);
	const float angle = Param(4) * (TransitionPi / 180.0);
	const float width = max(Param(5), 0.01);
	const float2 dir = float2(cos(angle), sin(angle));
	const float2 s = TransitionSquare(uv);
	const float extent = 0.5 * (abs(dir.x) * TransitionAspect() + abs(dir.y));
	// The sweep line travels from beyond one side to beyond the other, slowest at the ends.
	const float front = lerp(-extent - width * 2.0, extent + width * 2.0, TransitionEaseInOut(p));
	const float d = dot(s, dir) - front; // Positive: not yet reached.

	// To shows behind the line, along a soft edge under the brightest light.
	const float a = 1.0 - smoothstep(-width * 0.6, width * 0.6, d);
	float3 color = lerp(SampleFrom(uv), SampleTo(uv), a);

	// The source: a point on the line, a third of the way across it.
	const float2 across = float2(-dir.y, dir.x);
	const float2 source = dir * front + across * -0.18;
	const float2 rel = s - source;
	const float r = length(rel);
	const float along = dot(rel, float2(1.0, 0.0));
	const float vertical = dot(rel, float2(0.0, 1.0));
	const float core = exp(-r * r / (0.0016 + width * width * 0.02)) * 3.0 + exp(-r / 0.12) * 0.5;
	// Anamorphic streak: thin, horizontal, long, slightly blue.
	const float streak = exp(-pow(vertical / 0.004, 2.0)) * exp(-abs(along) / 0.7) * 1.2;
	// The band of light along the sweep line.
	const float band = exp(-pow(d / width, 2.0)) * 0.9 + exp(-abs(d) / (width * 4.0)) * 0.25;

	// Ghosts: soft discs mirrored through the centre, faintly rainbow-edged.
	float3 ghosts = 0.0;

	[unroll]
	for (int i = 0; i < 3; ++i)
	{
		const float k = -0.4 - 0.45 * float(i);
		const float g = length(s - source * k) / (0.05 + 0.04 * float(i));
		const float ring = exp(-pow((g - 1.0) * 4.0, 2.0));
		ghosts += float3(0.7 + 0.3 * ring, 0.8, 1.0 - 0.3 * ring) * (smoothstep(1.1, 0.6, g) * 0.08 + ring * 0.05);
	}

	const float visible = sin(saturate(p) * TransitionPi); // Nothing at the very ends.
	const float3 light = (tint * (band + core * 0.6) + lerp(tint, float3(0.6, 0.8, 1.0), 0.6) * streak * visible + ghosts * tint * 2.0 +
							 float3(1.0, 0.97, 0.9) * core * 0.6) *
		intensity * visible;
	color = color * (1.0 + band * intensity * visible * 0.8) + light;
	return TransitionRollOff(color, 0.7);
}
