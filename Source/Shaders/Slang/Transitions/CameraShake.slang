// Camera Shake: a hit shakes the camera (jolts of position and roll that peak on the cut and
// die away), each jolt blurred over the shutter, and the shots change at the peak. Params:
// 0 amount (fraction of the height), 1 frequency (jolts per second), 2 roll (degrees), 3 blur.
#include "Transitions/TransitionCommon.slang"

static const int ShakeTaps = 12;

float2 ShakeOffset(float t, float frequency)
{
	const float x = TransitionNoise(float2(t * frequency, 3.7)) - 0.5;
	const float y = TransitionNoise(float2(t * frequency, 11.3)) - 0.5;
	return float2(x, y) * 2.0;
}

float ShakeRoll(float t, float frequency)
{
	return (TransitionNoise(float2(t * frequency * 0.7, 23.1)) - 0.5) * 2.0;
}

float3 ShakeSample(float2 uv, float t, float env, float amount, float frequency, float roll, float mixTo)
{
	const float2 offset = ShakeOffset(t, frequency) * amount * env;
	const float angle = ShakeRoll(t, frequency) * roll * env;
	float2 q = TransitionRotate(uv, 0.5, angle);
	// Zoomed in just enough to cover the shake; any remaining edge mirrors.
	q = 0.5 + (q - 0.5) / (1.0 + amount * env * 2.2) + offset / float2(TransitionAspect(), 1.0);
	q = TransitionMirror(q);

	if (mixTo <= 0.0)
	{
		return SampleFrom(q);
	}

	if (mixTo >= 1.0)
	{
		return SampleTo(q);
	}

	return lerp(SampleFrom(q), SampleTo(q), mixTo);
}

float3 Transition(float2 uv, float p)
{
	const float amount = max(Param(0), 0.0);
	const float frequency = max(Param(1), 0.5);
	const float roll = Param(2) * (TransitionPi / 180.0);
	const float env = exp(-pow((p - 0.5) / 0.2, 2.0));
	const float mixTo = smoothstep(0.44, 0.56, p);
	const float t = TransitionTime();
	// Shutter: half a frame at 30 fps.
	const float shutter = max(Param(3), 0.0) * 0.016;

	if (shutter * amount * env * frequency * TransitionSize().y < 0.2)
	{
		return ShakeSample(uv, t, env, amount, frequency, roll, mixTo);
	}

	float3 sum = 0.0;
	const float jitter = TransitionJitter(uv);

	for (int i = 0; i < ShakeTaps; ++i)
	{
		const float k = (float(i) + jitter) / float(ShakeTaps) - 0.5;
		sum += ShakeSample(uv, t + k * shutter, env, amount, frequency, roll, mixTo);
	}

	return sum / float(ShakeTaps);
}
