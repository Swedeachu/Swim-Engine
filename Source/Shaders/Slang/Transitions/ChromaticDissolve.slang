// Chromatic Dissolve: the red, green and blue channels cross over at different moments and
// split apart radially around the middle, so the change passes through a prismatic fringe.
// Params: 0 spread (how far apart in time the channels cross), 1 fringe (radial split at the
// middle, fraction of the frame), 2 reverse (blue leads instead of red).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float spread = clamp(Param(0), 0.0, 0.8);
	const float fringe = max(Param(1), 0.0) * sin(p * TransitionPi);
	const float lead = Param(2) > 0.5 ? -1.0 : 1.0;
	float3 color;

	[unroll]
	for (int c = 0; c < 3; ++c)
	{
		const float k = (float(c) - 1.0) * lead; // Red -1, green 0, blue +1.
		const float delay = (k * 0.5 + 0.5) * spread;
		const float w = smoothstep(0.0, 1.0, saturate((p - delay) / (1.0 - spread)));
		const float2 q = TransitionMirror(0.5 + (uv - 0.5) * (1.0 - k * fringe));
		color[c] = lerp(SampleFrom(q)[c], SampleTo(q)[c], w);
	}

	return color;
}
