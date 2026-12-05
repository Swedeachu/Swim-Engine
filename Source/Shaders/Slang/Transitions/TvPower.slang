// TV Power: an old picture tube switches off: From collapses to a bright horizontal line,
// then to a glowing dot that fades, and To switches on the same way in reverse. Params:
// 0 glow, 1 hold (fraction of the duration the dot stays dark between the two).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float glow = max(Param(0), 0.0);
	const float hold = clamp(Param(1), 0.0, 0.5);
	const bool to = p >= 0.5;
	// Each side's own clock: 0 (picture full) .. 1 (out), running away from the middle.
	const float x = to ? saturate((1.0 - p - hold * 0.5) / (0.5 - hold * 0.5)) : saturate(p / (0.5 - hold * 0.5));
	const float k = 1.0 - x; // 1: full picture.
	// Collapse vertically first (60% of the time), then horizontally.
	const float vy = k >= 0.4 ? lerp(0.004, 1.0, pow((k - 0.4) / 0.6, 2.0)) : 0.004;
	const float vx = k >= 0.4 ? 1.0 : lerp(0.0, 1.0, pow(k / 0.4, 2.0));
	const float2 s = TransitionSquare(uv);
	const float halfW = 0.5 * TransitionAspect() * vx;
	const float halfH = 0.5 * vy;
	// The picture squeezed into the shrinking rectangle; once thin it reads its middle rows.
	const float2 q = float2(halfW > 1e-4 ? s.x / (2.0 * halfW) : 0.0, s.y / (2.0 * halfH));
	const float2 quv = saturate(TransitionFromSquare(q * float2(TransitionAspect(), 1.0)) * 0.9999);
	float3 picture = to ? SampleTo(quv) : SampleFrom(quv);
	// The squeezed light gets brighter (the beam's energy in a smaller area) and whiter.
	const float squeeze = 1.0 - vy;
	picture = lerp(picture, TransitionLuminance(picture) + 0.6, pow(squeeze, 3.0) * 0.8) * (1.0 + squeeze * squeeze * 2.0 * glow);
	const float2 edge = abs(s) - float2(halfW, halfH);
	const float d = max(edge.x, edge.y);
	const float cover = TransitionCoverage(d, 0.0) * step(1e-4, vx);
	// A halo around the line and the dot.
	const float dist = length(max(edge, 0.0));
	const float halo = glow * squeeze * squeeze * exp(-dist * dist / 0.0012) * (vx < 1.0 ? lerp(1.5, 0.2, 1.0 - vx) : 0.6) * step(1e-4, vx);
	const float3 color = picture * cover + float3(0.85, 0.92, 1.0) * halo;
	return TransitionRollOff(color, 0.7);
}
