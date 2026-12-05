// Luma Wipe: To appears through the brightest parts of the picture first and spreads into
// the shadows, along a soft, faintly glowing edge. Params: 0 softness, 1 invert (shadows
// first), 2 matte from To (0: From's brightness), 3 edge glow.
#include "Transitions/TransitionCommon.slang"

float TransitionMatte(float2 uv, bool fromTo)
{
	// A small blur so the edge follows shapes, not pixel noise.
	const float2 px = 2.0 / TransitionSize();
	float3 c = 0.0;
	c += fromTo ? SampleTo(uv) : SampleFrom(uv);
	c += fromTo ? SampleTo(uv + float2(px.x, 0.0)) : SampleFrom(uv + float2(px.x, 0.0));
	c += fromTo ? SampleTo(uv - float2(px.x, 0.0)) : SampleFrom(uv - float2(px.x, 0.0));
	c += fromTo ? SampleTo(uv + float2(0.0, px.y)) : SampleFrom(uv + float2(0.0, px.y));
	c += fromTo ? SampleTo(uv - float2(0.0, px.y)) : SampleFrom(uv - float2(0.0, px.y));
	return dot(TransitionToDisplay(c * 0.2), float3(0.2126, 0.7152, 0.0722));
}

float3 Transition(float2 uv, float p)
{
	const float soft = clamp(Param(0), 0.01, 0.5);
	float m = TransitionMatte(uv, Param(2) > 0.5);
	m = saturate(m + (TransitionNoise(uv * TransitionSize() / 24.0) - 0.5) * 0.04); // Breaks up flat areas.

	if (Param(1) > 0.5)
	{
		m = 1.0 - m;
	}

	const float threshold = 1.0 - p * (1.0 + soft);
	const float a = smoothstep(0.0, 1.0, saturate((m - threshold) / soft));
	const float3 color = lerp(SampleFrom(uv), SampleTo(uv), a);
	const float edge = a * (1.0 - a) * 4.0;
	return color + edge * max(Param(3), 0.0) * 0.5 * (0.5 + color);
}
