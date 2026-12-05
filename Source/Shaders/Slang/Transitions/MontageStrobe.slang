// Strobe Cut (montage): around the cut the shots flash back and forth a few times, frame by
// frame, each switch hitting with a burst of light, before To holds. Params: 0 intensity
// (flash on each switch), 1 blur (softens each switch), 2 alternations, 3 window (fraction
// of the duration the strobe spans).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	const float alternations = clamp(round(Param(2)), 1.0, 8.0);
	const float window = clamp(Param(3), 0.05, 1.0);
	const float start = 0.5 - window * 0.5;
	const float local = (p - start) / window;
	const float3 from = SampleFrom(uv);
	const float3 to = SampleTo(uv);

	if (local < 0.0)
	{
		return from;
	}

	if (local >= 1.0)
	{
		return to;
	}

	// Segments alternate To, From, To, ...; the last one is To so it holds into the end.
	const float segments = alternations * 2.0 + 1.0;
	const float x = local * segments;
	const float segment = floor(x);
	const float within = x - segment;
	const bool showTo = fmod(segment, 2.0) < 1.0;
	// A soft switch at the segment start (blur), then hold.
	const float soft = saturate(Param(1)) * 0.3;
	const float a = soft > 0.0 ? smoothstep(0.0, soft, within) : 1.0;
	const float3 previous = showTo ? from : to;
	float3 color = lerp(previous, showTo ? to : from, a);
	// Each switch flashes and decays within its segment; a slight scale pop with it.
	const float flash = intensity * exp(-within * 5.0) * (0.6 + 0.4 * (1.0 - abs(local - 0.5) * 2.0));
	color = color * (1.0 + flash * 1.2) + flash * 0.25;
	return TransitionRollOff(color, 0.75);
}
