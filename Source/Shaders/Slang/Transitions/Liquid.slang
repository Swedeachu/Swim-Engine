// Liquid: the picture melts into flowing liquid (smooth, swirling displacement that builds
// up), To pours in through the currents and the flow settles into it. Params: 0 amount
// (displacement, fraction of the height), 1 scale (eddies across the height), 2 softness.
#include "Transitions/TransitionCommon.slang"

float2 LiquidFlow(float2 s, float t)
{
	// Domain-warped noise: the second lookup is bent by the first, which reads as fluid.
	const float2 w = float2(TransitionFbm(s + float2(0.0, t), 3), TransitionFbm(s + float2(5.2, 1.3 - t), 3));
	return float2(TransitionFbm(s + 3.0 * w + float2(1.7, 9.2), 3), TransitionFbm(s + 3.0 * w + float2(8.3, 2.8), 3)) - 0.5;
}

float3 Transition(float2 uv, float p)
{
	const float amount = max(Param(0), 0.0);
	const float scale = max(Param(1), 0.2);
	const float soft = clamp(Param(2), 0.02, 1.0);
	const float2 s = TransitionSquare(uv) * scale;
	const float env = sin(p * TransitionPi);
	const float2 flow = LiquidFlow(s, p * 0.8);
	// From is carried forward by the flow, To arrives from the opposite drift.
	const float2 toUv = 1.0 / float2(TransitionAspect(), 1.0);
	const float2 fromQ = TransitionMirror(uv + flow * amount * env * 2.0 * toUv);
	const float2 toQ = TransitionMirror(uv - flow.yx * amount * env * 2.0 * toUv);
	const float m = saturate((TransitionFbm(s * 0.7 + flow * 2.0 + 12.0, 4) - 0.25) / 0.5);
	const float a = smoothstep(0.0, 1.0, saturate((p * (1.0 + soft) - m) / soft));
	return lerp(SampleFrom(fromQ), SampleTo(toQ), a);
}
