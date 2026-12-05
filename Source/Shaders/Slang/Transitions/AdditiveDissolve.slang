// Additive Dissolve: From and To are added together as light. From fades out late and To in
// early, so the middle is brighter than either, its highlights rolling off softly instead of
// clipping. Params: 0 overlap (0: a plain linear-light dissolve, 1: both at full strength at
// the middle).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float overlap = saturate(Param(0));
	const float s = smoothstep(0.0, 1.0, p);
	const float wFrom = lerp(1.0 - s, smoothstep(0.0, 1.0, saturate(2.0 - 2.0 * p)), overlap);
	const float wTo = lerp(s, smoothstep(0.0, 1.0, saturate(2.0 * p)), overlap);
	const float3 color = SampleFrom(uv) * wFrom + SampleTo(uv) * wTo;
	// Only the added light is compressed: at either end the pictures pass through untouched.
	const float excess = saturate(wFrom + wTo - 1.0);
	return TransitionRollOff(color, 1.0 - 0.3 * excess);
}
