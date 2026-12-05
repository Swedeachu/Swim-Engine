// Dip to a colour (black, white...): From fades out to the colour, holds, and To fades in
// from it. Params: 0-2 colour (linear), 3 hold (fraction of the duration at full colour).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float3 color = TransitionToDisplay(ParamColor(0));
	const float hold = clamp(Param(3), 0.0, 0.9) * 0.5;
	const float ramp = max(0.5 - hold, 1e-3);

	if (p < 0.5)
	{
		const float out = smoothstep(0.0, 1.0, saturate(p / ramp));
		return TransitionToLinear(lerp(TransitionToDisplay(SampleFrom(uv)), color, out));
	}

	const float into = smoothstep(0.0, 1.0, saturate((p - 0.5 - hold) / ramp));
	return TransitionToLinear(lerp(color, TransitionToDisplay(SampleTo(uv)), into));
}
