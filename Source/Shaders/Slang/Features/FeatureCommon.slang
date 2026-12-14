// Shared helpers of the built-in render features (Engine/Systems/Renderer/Features).
#ifndef SWIM_FEATURE_COMMON_SLANG
#define SWIM_FEATURE_COMMON_SLANG

float FeatureLuminance(float3 color)
{
	return dot(color, float3(0.2126, 0.7152, 0.0722));
}

// The world-space view ray through a pixel center (uv 0..1, top-left origin).
float3 FeatureViewRay(float2 uv, float4 forward, float4 right, float4 up)
{
	const float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
	return normalize(forward.xyz + ndc.x * forward.w * right.xyz + ndc.y * right.w * up.xyz);
}

// Integer hash -> [0, 1) (PCG-style), for dithering and noise seeds.
uint FeatureHash(uint value)
{
	uint state = value * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float FeatureHash01(uint value)
{
	return float(FeatureHash(value)) * (1.0 / 4294967296.0);
}

// Interleaved gradient noise (Jimenez 2014): a cheap, well-distributed per-pixel dither.
float FeatureGradientNoise(float2 pixel, uint frame)
{
	const float2 p = pixel + float(frame % 64u) * float2(5.588238, 5.588238);
	return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

// A low-resolution image magnified onto the screen through a Catmull-Rom filter (9 bilinear
// taps; `size` is the image's size in texels). Bilinear magnification is only continuous, not
// smooth: at two or more screen pixels per texel its creases show the texel grid as soft
// blocks. The bicubic keeps edges sharper than bilinear and hides the grid. Taps stay inside
// [uvMin, uvMax] (half a texel in from the edges of the region the image fills), so a region of
// a shared texture never reads its neighbour; a repeating sampler still wraps uv outside it in
// directions the bounds leave open. May undershoot below 0 at hard edges: callers clamp.
float4 FeatureSampleCatmullRom(Texture2D<float4> image, SamplerState filter, float2 uv, float2 size, float2 uvMin, float2 uvMax)
{
	const float2 samplePosition = uv * size;
	const float2 texel1 = floor(samplePosition - 0.5) + 0.5;
	const float2 f = samplePosition - texel1;
	const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
	const float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
	const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
	const float2 w3 = f * f * (-0.5 + 0.5 * f);
	const float2 w12 = w1 + w2;
	const float2 positions[3] = { clamp((texel1 - 1.0) / size, uvMin, uvMax), clamp((texel1 + w2 / w12) / size, uvMin, uvMax),
		clamp((texel1 + 2.0) / size, uvMin, uvMax) };
	const float2 weights[3] = { w0, w12, w3 };
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	for (int y = 0; y < 3; ++y)
	{
		for (int x = 0; x < 3; ++x)
		{
			sum += weights[x].x * weights[y].y * image.SampleLevel(filter, float2(positions[x].x, positions[y].y), 0.0);
		}
	}
	return sum;
}

#endif
