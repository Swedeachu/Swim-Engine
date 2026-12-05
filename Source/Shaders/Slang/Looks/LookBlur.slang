// The blur chains of the editing looks (Engine::ScreenLooks: glow, halation, film bloom),
// three programs from one source:
//  - LookPrefilter (LOOK_BLUR_PASS=0): the full frame to half size: each texel the linear
//    average of its 2x2 pixels, each weighted by a soft threshold on its encoded brightness,
//    its render mask layer, a saturation change and a tint;
//  - LookDown (LOOK_BLUR_PASS=1): halves a level (dual filter: the centre and four
//    diagonal bilinear taps);
//  - LookUp (LOOK_BLUR_PASS=2): a level times its weight plus the smaller accumulated level
//    upsampled (eight-tap tent), so the result sums every scale with its own weight.
#include "Looks/LookCommon.slang"

#ifndef LOOK_BLUR_PASS
#define LOOK_BLUR_PASS 0
#endif

struct LookBlurConstants
{
	uint4 Size;		 // xy: output size; zw: input size.
	float4 Shape;	 // Prefilter: threshold, knee, saturation, (0) unused; Up: x = this level's weight, y = 1 when Lower holds a level.
	float4 Tint;	 // Prefilter: rgb multiplier.
	uint4 Select;	 // Prefilter: x = mask layer set, y = 1 when Mask is valid.
};

[[vk::push_constant]] ConstantBuffer<LookBlurConstants> Constants;

#if LOOK_BLUR_PASS == 0
[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] Texture2D<uint> Mask;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

float3 Prefiltered(int2 p)
{
	p = min(p, int2(Constants.Size.zw) - 1);
	const float3 encoded = Color.Load(int3(p, 0)).rgb;
	const float bright = max(encoded.r, max(encoded.g, encoded.b));
	const float t = Constants.Shape.x;
	const float k = max(Constants.Shape.y, 1e-3);
	float w = smoothstep(t - k, t + k, bright);

	if (Constants.Select.y != 0u)
	{
		w *= LookInMask(Mask.Load(int3(p, 0)), Constants.Select.x);
	}

	float3 c = LookToLinear(encoded);
	const float l = LookLuma(c);
	c = max(l + (c - l) * Constants.Shape.z, 0.0);
	return c * w;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const int2 p = int2(id.xy) * 2;
	const float3 sum = Prefiltered(p) + Prefiltered(p + int2(1, 0)) + Prefiltered(p + int2(0, 1)) + Prefiltered(p + int2(1, 1));
	Output[id.xy] = float4(sum * 0.25 * Constants.Tint.rgb, 1.0);
}
#elif LOOK_BLUR_PASS == 1
[[vk::binding(0, 0)]] Texture2D<float4> Input;
[[vk::binding(1, 0)]] SamplerState LinearClamp;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const float2 uv = (float2(id.xy) + 0.5) / float2(Constants.Size.xy);
	const float2 h = 1.0 / float2(Constants.Size.zw);
	float3 c = Input.SampleLevel(LinearClamp, uv, 0.0).rgb * 4.0;
	c += Input.SampleLevel(LinearClamp, uv + float2(-h.x, -h.y), 0.0).rgb;
	c += Input.SampleLevel(LinearClamp, uv + float2(h.x, -h.y), 0.0).rgb;
	c += Input.SampleLevel(LinearClamp, uv + float2(-h.x, h.y), 0.0).rgb;
	c += Input.SampleLevel(LinearClamp, uv + float2(h.x, h.y), 0.0).rgb;
	Output[id.xy] = float4(c / 8.0, 1.0);
}
#else
[[vk::binding(0, 0)]] Texture2D<float4> Current;
[[vk::binding(1, 0)]] Texture2D<float4> Lower;
[[vk::binding(2, 0)]] SamplerState LinearClamp;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	float3 c = Current.Load(int3(id.xy, 0)).rgb * Constants.Shape.x;

	if (Constants.Shape.y > 0.0)
	{
		const float2 uv = (float2(id.xy) + 0.5) / float2(Constants.Size.xy);
		const float2 h = 1.0 / float2(Constants.Size.zw); // Lower's texel.
		float3 up = 0.0;
		up += Lower.SampleLevel(LinearClamp, uv + float2(-h.x * 2.0, 0.0), 0.0).rgb;
		up += Lower.SampleLevel(LinearClamp, uv + float2(h.x * 2.0, 0.0), 0.0).rgb;
		up += Lower.SampleLevel(LinearClamp, uv + float2(0.0, -h.y * 2.0), 0.0).rgb;
		up += Lower.SampleLevel(LinearClamp, uv + float2(0.0, h.y * 2.0), 0.0).rgb;
		up += Lower.SampleLevel(LinearClamp, uv + float2(-h.x, -h.y), 0.0).rgb * 2.0;
		up += Lower.SampleLevel(LinearClamp, uv + float2(h.x, -h.y), 0.0).rgb * 2.0;
		up += Lower.SampleLevel(LinearClamp, uv + float2(-h.x, h.y), 0.0).rgb * 2.0;
		up += Lower.SampleLevel(LinearClamp, uv + float2(h.x, h.y), 0.0).rgb * 2.0;
		c += up / 12.0;
	}

	Output[id.xy] = float4(c, 1.0);
}
#endif
