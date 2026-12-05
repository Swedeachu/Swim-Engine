// Iris: To opens out from a point in a growing circle with a feathered edge and an optional
// ring of light, settling forward slightly as it opens. Params: 0-1 centre (uv), 2 softness
// (fraction of the height), 3 ring glow, 4-6 ring colour (linear), 7 close (From shrinks
// away into the point instead).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float2 centre = float2(Param(0), Param(1));
	const float soft = max(Param(2), 0.0);
	const bool close = Param(7) > 0.5;
	const float2 c = TransitionSquare(centre);
	const float2 d = TransitionSquare(uv) - c;
	// The radius that clears the farthest corner.
	const float2 far = max(abs(TransitionSquare(float2(0.0, 0.0)) - c), abs(TransitionSquare(float2(1.0, 1.0)) - c));
	const float reach = length(far) + soft + TransitionPixel() * 2.0;
	const float e = TransitionEaseInOut(p);
	const float radius = (close ? 1.0 - e : e) * reach;
	const float inside = TransitionCoverage(length(d) - radius, soft);
	const float a = close ? 1.0 - inside : inside;
	// The picture inside the circle eases forward from a little further back (opening: To;
	// closing: From, backing away).
	const float3 from = close ? SampleFrom(TransitionMirror(0.5 + (uv - 0.5) / lerp(1.0, 0.94, e))) : SampleFrom(uv);
	const float3 to = close ? SampleTo(uv) : SampleTo(TransitionMirror(0.5 + (uv - 0.5) / lerp(0.94, 1.0, e)));
	float3 color = lerp(from, to, a);
	const float width = max(soft, 0.004) * 1.5;
	const float r = length(d) - radius;
	const float ring = max(Param(3), 0.0) * exp(-r * r / (width * width)) * sin(p * TransitionPi);
	return TransitionRollOff(color + ParamColor(4) * ring, 0.8);
}
