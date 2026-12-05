// Shared helpers of the editing looks (Engine::ScreenLooks): the frame is display-referred
// RGBA8 holding sRGB-encoded values; the looks work in linear light and compare thresholds
// on the encoded (perceptual) brightness.
#ifndef SWIM_LOOK_COMMON_SLANG
#define SWIM_LOOK_COMMON_SLANG

#include "Features/FeatureCommon.slang"

float3 LookToLinear(float3 c)
{
	c = saturate(c);
	return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float3 LookToDisplay(float3 c)
{
	c = saturate(c);
	return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float LookLuma(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// Whether a render mask layer is in a layer set (bit 1 << layer).
float LookInMask(uint layer, uint set)
{
	return ((set >> min(layer, 31u)) & 1u) != 0u ? 1.0 : 0.0;
}

// Light that adds past white rolls off toward it and burns to white instead of clipping.
float3 LookRollOff(float3 c)
{
	const float peak = max(max(c.r, c.g), c.b);

	if (peak <= 1.0)
	{
		return c;
	}

	const float knee = 0.85;
	const float mapped = knee + (1.0 - knee) * (1.0 - exp(-(peak - knee) / (1.0 - knee)));
	const float3 scaled = c * (mapped / peak);
	const float burn = saturate((peak - 1.0) / 3.0);
	return lerp(scaled, mapped, burn);
}

#endif
