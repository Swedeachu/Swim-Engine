// Soft Wipe: a straight, feathered edge crosses the frame at any angle on a smooth ease, with
// an optional glow of light riding along it. Params: 0 angle (degrees, 0: left to right),
// 1 softness (fraction of the height), 2 edge glow, 3-5 glow colour (linear).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float angle = Param(0) * (TransitionPi / 180.0);
	const float soft = max(Param(1), 0.0);
	const float2 dir = float2(cos(angle), sin(angle));
	const float extent = 0.5 * (abs(dir.x) * TransitionAspect() + abs(dir.y)) + soft;
	const float front = lerp(-extent, extent, TransitionEaseInOut(p));
	const float d = dot(TransitionSquare(uv), dir) - front;
	const float a = TransitionCoverage(d, soft);
	const float3 color = lerp(SampleFrom(uv), SampleTo(uv), a);
	const float width = max(soft, 0.01) * 0.6;
	const float glow = max(Param(2), 0.0) * exp(-d * d / (width * width)) * sin(p * TransitionPi);
	return TransitionRollOff(color + ParamColor(3) * glow, 0.8);
}
