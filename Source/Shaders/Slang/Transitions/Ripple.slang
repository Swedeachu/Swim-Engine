// Ripple: a drop lands and rings of waves spread out from it, bending the picture with soft
// highlights on their crests; To is revealed inside the leading ring. Params: 0 amplitude
// (fraction of the height), 1 frequency (waves across the height), 2-3 centre (uv), 4 shine.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float amplitude = max(Param(0), 0.0);
	const float frequency = max(Param(1), 1.0);
	const float2 centre = float2(Param(2), Param(3));
	const float2 d = TransitionSquare(uv) - TransitionSquare(centre);
	const float r = length(d);
	const float2 dir = r > 1e-5 ? d / r : 0.0;
	// The leading ring reaches the farthest corner at the end.
	const float2 far = max(abs(TransitionSquare(float2(0.0, 0.0)) - TransitionSquare(centre)),
		abs(TransitionSquare(float2(1.0, 1.0)) - TransitionSquare(centre)));
	const float front = TransitionEaseInOut(p) * (length(far) + 0.15);
	const float behind = front - r; // Positive inside the ring.
	// Waves trail inside the front and fade with distance behind it and with time.
	const float phase = behind * frequency * 2.0 * TransitionPi;
	const float train = smoothstep(-0.02, 0.04, behind) * exp(-max(behind, 0.0) * 4.0) * sin(p * TransitionPi);
	const float wave = sin(phase) * train;
	const float slope = cos(phase) * train;
	const float2 offset = dir * wave * amplitude / float2(TransitionAspect(), 1.0);
	const float2 q = TransitionMirror(uv + offset);
	const float a = smoothstep(-0.03, 0.03, behind);
	float3 color = lerp(SampleFrom(q), SampleTo(q), a);
	// Light catches the crests (and dims the troughs) a little.
	const float shine = max(Param(4), 0.0) * slope * amplitude * 12.0;
	return max(color * (1.0 + shine) + max(shine, 0.0) * 0.15, 0.0);
}
