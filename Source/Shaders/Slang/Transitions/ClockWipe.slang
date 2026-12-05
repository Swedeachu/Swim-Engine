// Clock Wipe: a hand sweeps round from twelve o'clock and To fills in behind it, with a
// feathered edge on both the hand and the starting line. Params: 0 softness (fraction of the
// height), 1-2 centre (uv), 3 counter-clockwise, 4 start angle (degrees from twelve).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float soft = max(Param(0), 0.0);
	const float2 centre = float2(Param(1), Param(2));
	float2 d = TransitionSquare(uv) - TransitionSquare(centre);

	if (Param(3) > 0.5)
	{
		d.x = -d.x;
	}

	const float start = Param(4) * (TransitionPi / 180.0);
	const float r = length(d);
	// Angle clockwise from the start direction, 0..2pi.
	float theta = atan2(d.x, -d.y) - start;
	theta -= 2.0 * TransitionPi * floor(theta / (2.0 * TransitionPi));
	const float sweep = TransitionEaseInOut(p) * 2.0 * TransitionPi;
	// Distances (uv-height units) to the hand and to the starting line, for feathered edges.
	const float toHand = r * sin(clamp(theta - sweep, -0.5 * TransitionPi, 0.5 * TransitionPi));
	const float toStart = r * sin(min(theta, 0.5 * TransitionPi));
	const float wrap = r * sin(clamp(2.0 * TransitionPi - theta, 0.0, 0.5 * TransitionPi));
	// Inside the swept wedge: past the starting line and behind the hand.
	float a = TransitionCoverage(toHand, soft) * TransitionCoverage(-min(toStart, wrap + (sweep > TransitionPi ? 1.0 : 0.0)), soft);

	if (sweep >= 2.0 * TransitionPi - 1e-4)
	{
		a = 1.0;
	}

	return lerp(SampleFrom(uv), SampleTo(uv), a);
}
