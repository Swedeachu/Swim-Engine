// Flash: a camera-flash exposure: the picture brightens quickly into a burst of coloured light
// with a soft bloom, the shots change at its peak, and To emerges as the light decays.
// Params: 0-2 colour (linear), 3 intensity, 4 rise (fraction of the duration before the
// peak), 5 bloom.
#include "Transitions/TransitionCommon.slang"

static const int FlashBloomTaps = 12;

float3 FlashSample(float2 uv, float mixTo)
{
	if (mixTo <= 0.0)
	{
		return SampleFrom(uv);
	}

	if (mixTo >= 1.0)
	{
		return SampleTo(uv);
	}

	return lerp(SampleFrom(uv), SampleTo(uv), mixTo);
}

float3 Transition(float2 uv, float p)
{
	const float3 tint = ParamColor(0);
	const float intensity = max(Param(3), 0.0);
	const float rise = clamp(Param(4), 0.02, 0.5);
	// Quick (squared) rise, exponential decay over the rest.
	const float env = p < 0.5 ? pow(saturate((p - 0.5 + rise) / rise), 2.0) : exp(-(p - 0.5) * 9.0);
	const float mixTo = smoothstep(0.47, 0.53, p);
	float3 color = FlashSample(uv, mixTo);
	const float bloom = max(Param(5), 0.0) * env;

	if (bloom > 1e-3)
	{
		// Light spills from the bright parts into a soft halo.
		const float jitter = TransitionJitter(uv);
		const float2 r = float2(0.06 / TransitionAspect(), 0.06);
		float3 glow = 0.0;

		for (int i = 0; i < FlashBloomTaps; ++i)
		{
			const float3 c = FlashSample(TransitionMirror(uv + TransitionDisk(i, FlashBloomTaps, jitter) * r), mixTo);
			glow += max(c - 0.4, 0.0);
		}

		color += glow / float(FlashBloomTaps) * bloom * 2.0;
	}

	color = color * (1.0 + env * intensity * 1.5) + tint * env * intensity;
	return TransitionRollOff(color, 0.6);
}
