// Spin: the picture whips round (with a rotational blur and a zoom that keeps the corners
// covered; uncovered edges mirror) and lands on To. Params: 0 turn (degrees), 1 blur,
// 2 zoom (extra magnification at the middle), 3 counter-clockwise.
#include "Transitions/TransitionCommon.slang"

static const int SpinTaps = 28;

float3 SpinSample(float2 uv, float angle, float scale, bool to)
{
	float2 q = TransitionRotate(uv, 0.5, angle);
	q = TransitionMirror(0.5 + (q - 0.5) / scale);
	return to ? SampleTo(q) : SampleFrom(q);
}

float3 Transition(float2 uv, float p)
{
	const float turn = Param(0) * (TransitionPi / 180.0) * (Param(3) > 0.5 ? -1.0 : 1.0);
	const float s = TransitionPanCurve(p);
	const bool to = s >= 0.5;
	// From turns by 0 -> turn; To arrives from -turn... 0 so the motion is one spin.
	const float angle = to ? (s - 1.0) * turn : s * turn;
	const float scale = 1.0 + max(Param(2), 0.0) * sin(s * TransitionPi);
	const float streak = TransitionPanSpeed(p) * abs(turn) * 0.06 * max(Param(1), 0.0);

	if (streak < 1e-3)
	{
		return SpinSample(uv, -angle, scale, to);
	}

	float3 sum = 0.0;
	const float jitter = FeatureGradientNoise(uv * TransitionSize(), Transitions.Size.z);

	for (int i = 0; i < SpinTaps; ++i)
	{
		const float k = (float(i) + jitter) / float(SpinTaps) - 0.5;
		sum += SpinSample(uv, -(angle + k * streak * sign(turn)), scale, to);
	}

	return sum / float(SpinTaps);
}
