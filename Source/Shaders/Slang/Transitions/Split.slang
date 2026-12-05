// Split: From splits down the middle and its two halves slide apart (accelerating, motion
// blurred, casting soft shadows inward) to reveal To, which settles forward from a little
// further back. Params: 0 angle (degrees, 0: a vertical split opening left and right),
// 1 blur, 2 depth (how far back To starts), 3 shadow.
#include "Transitions/TransitionCommon.slang"

static const int SplitTaps = 12;

float3 Transition(float2 uv, float p)
{
	const float angle = Param(0) * (TransitionPi / 180.0);
	const float2 n = float2(cos(angle), sin(angle));
	const float2 s = TransitionSquare(uv);
	const float along = dot(s, n);
	const float extent = 0.5 * (abs(n.x) * TransitionAspect() + abs(n.y));
	const float t = TransitionEaseInOut(p);
	const float speed = (TransitionEaseInOut(p + 0.01) - TransitionEaseInOut(p - 0.01)) / 0.02;
	const float streak = speed * extent * 0.06 * max(Param(1), 0.0);
	const int taps = streak * TransitionSize().y < 0.75 ? 1 : SplitTaps;
	const float jitter = TransitionJitter(uv);
	float3 from = 0.0;
	float cover = 0.0;

	for (int i = 0; i < taps; ++i)
	{
		const float k = taps == 1 ? 0.0 : (float(i) + jitter) / float(taps) - 0.5;
		const float o = max(t + k * streak / extent, 0.0) * (extent + 0.02);
		// The positive half moved out by o, the negative half by -o.
		const float covPos = TransitionCoverage(o - along, 0.0);
		const float covNeg = TransitionCoverage(along + o, 0.0);

		if (covPos > 0.0)
		{
			from += SampleFrom(TransitionMirror(TransitionFromSquare(s - n * o))) * covPos;
		}

		if (covNeg > 0.0)
		{
			from += SampleFrom(TransitionMirror(TransitionFromSquare(s + n * o))) * covNeg;
		}

		cover += covPos + covNeg;
	}

	from /= float(taps);
	cover = saturate(cover / float(taps));
	// To behind: pushed back a little and coming forward; shadowed near the parting halves.
	const float scale = lerp(1.0 - max(Param(2), 0.0) * 0.15, 1.0, t);
	const float3 to = SampleTo(TransitionMirror(0.5 + (uv - 0.5) / scale));
	const float gap = t * extent - abs(along); // Distance in from the halves' edges.
	const float shade = 1.0 - saturate(Param(3)) * 0.7 * exp(-max(gap, 0.0) / 0.05) * (1.0 - t);
	return from + to * shade * (1.0 - cover);
}
