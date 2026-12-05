// Depth Wipe: the next shot appears from behind the nearest thing in the outgoing shot (a
// wall the camera passes, a player crossing the lens) and spreads back through the scene to
// the horizon, along a soft, glowing edge. Uses the outgoing shot's depth (FromDepth, view
// distance in metres, bound by Engine::ScreenTransition for programs that declare it).
// Params: 0 near (metres, where the wipe starts), 1 far (where it ends), 2 softness (in
// doublings of distance), 3 reverse (far first), 4 edge glow, 5..7 edge colour.
#include "Transitions/TransitionCommon.slang"

[[vk::binding(5, 0)]] Texture2D<float> FromDepth;

// The outgoing shot's distance at a screen point, through its placement.
float FromDistance(float2 uv)
{
	const float2 q = float2(dot(Transitions.FromMatrix.xy, uv), dot(Transitions.FromMatrix.zw, uv)) + Transitions.FromOffset.xy;
	return max(FromDepth.SampleLevel(LinearClamp, saturate(q), 0.0), 1e-3);
}

float3 Transition(float2 uv, float p)
{
	const float nearest = max(Param(0), 0.05);
	const float farthest = max(Param(1), nearest * 1.01);
	const float soft = clamp(Param(2), 0.02, 4.0);
	// Distance as doublings above the near plane of the wipe, 0..span.
	const float span = log2(farthest / nearest);
	float d = clamp(log2(FromDistance(uv) / nearest), -soft, span + soft);

	if (Param(3) > 0.5)
	{
		d = span - d;
	}

	// The front sweeps from -soft to span + soft.
	const float front = lerp(-soft, span + soft, p);
	const float a = smoothstep(0.0, 1.0, saturate((front - d) / soft + 0.5));
	const float3 color = lerp(SampleFrom(uv), SampleTo(uv), a);
	const float edge = a * (1.0 - a) * 4.0;
	return color + edge * max(Param(4), 0.0) * ParamColor(5);
}
