// Dither Dissolve: To replaces From cell by cell, in a random or an ordered (Bayer) pattern,
// each cell fading over a short time so the change shimmers rather than pops. Params: 0 cell
// size (pixels at 1080p), 1 ordered pattern, 2 softness (how long each cell takes to fade).
#include "Transitions/TransitionCommon.slang"

float DitherBayer(uint2 c)
{
	const uint x = c.x & 7u;
	const uint xy = x ^ (c.y & 7u);
	const uint v = ((xy & 1u) << 5) | ((x & 1u) << 4) | ((xy & 2u) << 2) | ((x & 2u) << 1) | ((xy & 4u) >> 1) | ((x & 4u) >> 2);
	return (float(v) + 0.5) / 64.0;
}

float3 Transition(float2 uv, float p)
{
	const float cellPixels = max(round(Param(0) * TransitionSize().y / 1080.0), 1.0);
	const uint2 cell = uint2(floor(uv * TransitionSize() / cellPixels));
	const float soft = clamp(Param(2), 0.02, 1.0);
	const float threshold = Param(1) > 0.5 ? DitherBayer(cell) : TransitionHash(cell.x * 7919u + 13u, cell.y);
	const float a = smoothstep(0.0, 1.0, saturate((p * (1.0 + soft) - threshold) / soft));
	return lerp(SampleFrom(uv), SampleTo(uv), a);
}
