// Swirl: the middle of the picture twists into a whirlpool (blurred along the spin) that
// peaks on the cut, and To unwinds out of it. Params: 0 twist (degrees at the centre),
// 1 radius (fraction of the height), 2-3 centre (uv), 4 blur.
#include "Transitions/TransitionCommon.slang"

static const int SwirlTaps = 14;

float2 SwirlUv(float2 uv, float2 centre, float radius, float twist)
{
	const float2 d = TransitionSquare(uv) - TransitionSquare(centre);
	const float falloff = saturate(1.0 - length(d) / radius);
	const float angle = twist * falloff * falloff;
	const float s = sin(angle);
	const float c = cos(angle);
	return TransitionMirror(TransitionFromSquare(TransitionSquare(centre) + float2(c * d.x - s * d.y, s * d.x + c * d.y)));
}

float3 Transition(float2 uv, float p)
{
	const float maxTwist = Param(0) * (TransitionPi / 180.0);
	const float radius = max(Param(1), 0.05);
	const float2 centre = float2(Param(2), Param(3));
	// From winds up (0 -> twist), To unwinds (-twist -> 0): one continuous spin.
	const float s = TransitionEaseInOut(p);
	const float twist = (s < 0.5 ? s : s - 1.0) * 2.0 * maxTwist;
	const float speed = (TransitionEaseInOut(p + 0.01) - TransitionEaseInOut(p - 0.01)) / 0.02;
	const float streak = speed * abs(maxTwist) * 0.08 * max(Param(4), 0.0);
	const float mixTo = smoothstep(0.45, 0.55, p);
	const int taps = streak < 0.01 ? 1 : SwirlTaps;
	const float jitter = TransitionJitter(uv);
	float3 from = 0.0;
	float3 to = 0.0;

	for (int i = 0; i < taps; ++i)
	{
		const float k = taps == 1 ? 0.0 : (float(i) + jitter) / float(taps) - 0.5;
		const float2 q = SwirlUv(uv, centre, radius, twist + k * streak * sign(maxTwist));

		if (mixTo < 1.0)
		{
			from += SampleFrom(q);
		}

		if (mixTo > 0.0)
		{
			to += SampleTo(q);
		}
	}

	return lerp(from, to, mixTo) / float(taps);
}
