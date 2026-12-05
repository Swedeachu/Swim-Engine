// Cross Dissolve: From fades into To. Param 0 (film): 0 blends the display values (the
// classic dissolve, a slight dip in the mid-tones), 1 blends linear light (film dissolve:
// highlights carry through).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float3 from = SampleFrom(uv);
	const float3 to = SampleTo(uv);
	const float3 film = lerp(from, to, p);
	const float3 video = TransitionToLinear(lerp(TransitionToDisplay(from), TransitionToDisplay(to), p));
	return lerp(video, film, saturate(Param(0)));
}
