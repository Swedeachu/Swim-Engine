// Datamosh (Engine::ScreenLooks): the previous output is pushed along this frame's motion
// vectors (sampled once per block, so it moves in macroblocks) instead of being replaced by
// the new picture, which only leaks in by Refresh; where nothing moves the old picture holds.
#include "Looks/LookCommon.slang"

struct LookMoshConstants
{
	uint4 Size;	  // xy: frame size; z: 1 when History holds last frame's output; w: 1 when Velocity is valid.
	float4 Mosh;  // Amount, block (pixels), motion scale, refresh.
};

[[vk::push_constant]] ConstantBuffer<LookMoshConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] Texture2D<float4> History;
[[vk::binding(2, 0)]] Texture2D<float2> Velocity; // Current minus previous uv.
[[vk::binding(3, 0)]] SamplerState LinearClamp;
[[vk::binding(4, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const float4 frame = Color.Load(int3(id.xy, 0));

	if (Constants.Size.z == 0u)
	{
		Output[id.xy] = frame;
		return;
	}

	const float block = max(Constants.Mosh.y, 1.0);
	const uint2 centre = min(uint2((floor(float2(id.xy) / block) + 0.5) * block), Constants.Size.xy - 1u);
	const float2 motion = Constants.Size.w != 0u ? Velocity.Load(int3(centre, 0)) * Constants.Mosh.z : float2(0.0, 0.0);
	const float2 uv = (float2(id.xy) + 0.5) / float2(Constants.Size.xy);
	const float2 from = uv - motion;
	const bool inside = all(from >= 0.0) && all(from <= 1.0);
	const float3 old = History.SampleLevel(LinearClamp, from, 0.0).rgb;
	const float keep = inside ? saturate(Constants.Mosh.x) * (1.0 - saturate(Constants.Mosh.w)) : 0.0;
	Output[id.xy] = float4(lerp(frame.rgb, old, keep), frame.a);
}
