// Kaleidoscope: the picture folds into mirrored, turning segments that bloom out of it, the
// shots change inside the pattern and To unfolds out of it. Params: 0 segments, 1 turn
// (degrees over the transition), 2 zoom (how far into the pattern it pulls).
#include "Transitions/TransitionCommon.slang"

float2 KaleidoscopeUv(float2 uv, float segments, float angle, float zoom)
{
	const float2 s = TransitionSquare(uv);
	const float r = length(s) / zoom;
	const float seg = 2.0 * TransitionPi / segments;
	float a = atan2(s.y, s.x) + angle;
	a = a - seg * floor(a / seg);
	a = abs(a - seg * 0.5); // Mirror inside each segment so the folds join.
	return TransitionMirror(TransitionFromSquare(float2(cos(a), sin(a)) * r));
}

float3 Transition(float2 uv, float p)
{
	const float segments = max(round(Param(0)), 2.0);
	const float turn = Param(1) * (TransitionPi / 180.0);
	const float env = smoothstep(0.15, 0.85, sin(p * TransitionPi));
	const float zoom = 1.0 + max(Param(2), 0.0) * env;
	const float angle = (TransitionEaseInOut(p) - 0.5) * turn;
	const float mixTo = smoothstep(0.4, 0.6, p);
	const float2 k = KaleidoscopeUv(uv, segments, angle, zoom);
	float3 pattern;

	if (mixTo <= 0.0)
	{
		pattern = SampleFrom(k);
	}
	else if (mixTo >= 1.0)
	{
		pattern = SampleTo(k);
	}
	else
	{
		pattern = lerp(SampleFrom(k), SampleTo(k), mixTo);
	}

	if (env >= 1.0)
	{
		return pattern;
	}

	const float3 plain = p < 0.5 ? SampleFrom(uv) : SampleTo(uv);
	return lerp(plain, pattern, env);
}
