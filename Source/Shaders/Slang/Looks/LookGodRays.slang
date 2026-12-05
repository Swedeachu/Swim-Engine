// God rays of the editing looks (Engine::ScreenLooks), at half size: each texel marches
// toward the light's screen position and sums the source pixels it crosses (bright pixels of
// the selected render mask layers, the sky by default), each step decaying (Mitchell, GPU
// Gems 3 ch. 13), so geometry in front of the light cuts the rays into shafts.
#include "Looks/LookCommon.slang"

struct LookRayConstants
{
	uint4 Size;	   // xy: output size; zw: frame size.
	float4 Light;  // xy: light uv; z: length (0..1 of the way); w: threshold.
	float4 Tint;   // rgb; w: 1 when Mask is valid.
	uint4 Select;  // x: layer set.
};

[[vk::push_constant]] ConstantBuffer<LookRayConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] Texture2D<uint> Mask;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

static const int RaySteps = 40;

float3 Source(float2 uv)
{
	const int2 p = clamp(int2(uv * float2(Constants.Size.zw)), int2(0, 0), int2(Constants.Size.zw) - 1);

	if (Constants.Tint.w > 0.0 && LookInMask(Mask.Load(int3(p, 0)), Constants.Select.x) == 0.0)
	{
		return 0.0;
	}

	const float3 encoded = Color.Load(int3(p, 0)).rgb;
	const float bright = max(encoded.r, max(encoded.g, encoded.b));
	return LookToLinear(encoded) * smoothstep(Constants.Light.w, Constants.Light.w + 0.15, bright);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const float2 uv = (float2(id.xy) + 0.5) / float2(Constants.Size.xy);
	const float2 step = (Constants.Light.xy - uv) * Constants.Light.z / float(RaySteps);
	const float jitter = FeatureGradientNoise(float2(id.xy), 0u);
	float2 at = uv + step * jitter;
	float3 sum = 0.0;
	float weight = 1.0;

	for (int i = 0; i < RaySteps; ++i)
	{
		sum += Source(at) * weight;
		weight *= 0.95;
		at += step;
	}

	Output[id.xy] = float4(sum * Constants.Tint.rgb * (1.0 / float(RaySteps)) * 2.5, 1.0);
}
