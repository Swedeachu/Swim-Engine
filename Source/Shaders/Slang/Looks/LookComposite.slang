// The light of the editing looks over the frame (Engine::ScreenLooks), in linear light:
// the glow and halation chains and the god rays are added, the film bloom haze is screened
// over, and the trails (world-space lines projected on the CPU) are drawn as additive light
// with a soft core and a Gaussian halo, hidden where the scene is nearer. Light that adds
// past white rolls off and burns to white (LookRollOff). Trails: each 8x8 group first keeps
// the segments whose bounds touch it, so a pixel only walks the few near it.
#include "Looks/LookCommon.slang"

struct LookCompositeConstants
{
	uint4 Size;		 // xy: frame size; z: trail segments; w: unused.
	float4 Amounts;	 // Glow, halation, film bloom, god rays.
};

// Per segment: (x0, y0, x1, y1) pixels; (depth0, depth1 reverse-Z, core width, halo width) pixels;
// (rgb colour times intensity, unused).
struct LookTrailSegment
{
	float4 Points;
	float4 Shape;
	float4 Color;
};

[[vk::push_constant]] ConstantBuffer<LookCompositeConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] Texture2D<float4> Glow;
[[vk::binding(2, 0)]] Texture2D<float4> Halation;
[[vk::binding(3, 0)]] Texture2D<float4> Bloom;
[[vk::binding(4, 0)]] Texture2D<float4> Rays;
[[vk::binding(5, 0)]] Texture2D<float> Depth;
[[vk::binding(6, 0)]] StructuredBuffer<LookTrailSegment> Trails;
[[vk::binding(7, 0)]] SamplerState LinearClamp;
[[vk::binding(8, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

static const uint MaxGroupSegments = 96u;
groupshared uint GroupSegments[MaxGroupSegments];
groupshared uint GroupCount;

float3 TrailLight(float2 pixel, float sceneDepth)
{
	float3 light = 0.0;
	const uint count = min(GroupCount, MaxGroupSegments);

	for (uint i = 0u; i < count; ++i)
	{
		const LookTrailSegment s = Trails[GroupSegments[i]];
		const float2 a = s.Points.xy;
		const float2 ab = s.Points.zw - a;
		const float t = saturate(dot(pixel - a, ab) / max(dot(ab, ab), 1e-6));
		const float d = length(pixel - (a + ab * t));
		const float depth = lerp(s.Shape.x, s.Shape.y, t);
		// Reverse-Z: the trail shows where it is nearer than the scene (a little tolerance).
		const float visible = saturate(1.0 + (depth - sceneDepth) / max(sceneDepth * 0.05, 1e-7));
		const float core = 1.0 - smoothstep(s.Shape.z * 0.5, s.Shape.z * 0.5 + 1.0, d);
		const float halo = exp(-0.5 * d * d / max(s.Shape.w * s.Shape.w, 1e-4)) * 0.35;
		light += s.Color.rgb * (core * 1.5 + halo) * visible;
	}

	return light;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint index : SV_GroupIndex)
{
	const uint segments = Constants.Size.z;

	if (segments > 0u)
	{
		if (index == 0u)
		{
			GroupCount = 0u;
		}

		GroupMemoryBarrierWithGroupSync();
		const float2 lo = float2(group.xy * 8u);
		const float2 hi = lo + 8.0;

		for (uint i = index; i < segments; i += 64u)
		{
			const LookTrailSegment s = Trails[i];
			const float reach = s.Shape.w * 3.0 + s.Shape.z + 1.0;
			const float2 smin = min(s.Points.xy, s.Points.zw) - reach;
			const float2 smax = max(s.Points.xy, s.Points.zw) + reach;

			if (all(smax >= lo) && all(smin <= hi))
			{
				uint slot;
				InterlockedAdd(GroupCount, 1u, slot);

				if (slot < MaxGroupSegments)
				{
					GroupSegments[slot] = i;
				}
			}
		}

		GroupMemoryBarrierWithGroupSync();
	}

	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const float4 frame = Color.Load(int3(id.xy, 0));
	const float2 uv = (float2(id.xy) + 0.5) / float2(Constants.Size.xy);
	const float3 base = LookToLinear(frame.rgb);
	float3 added = 0.0;
	const float4 amounts = Constants.Amounts;

	if (amounts.x > 0.0)
	{
		added += Glow.SampleLevel(LinearClamp, uv, 0.0).rgb * amounts.x;
	}

	if (amounts.y > 0.0)
	{
		added += Halation.SampleLevel(LinearClamp, uv, 0.0).rgb * amounts.y;
	}

	if (amounts.w > 0.0)
	{
		added += Rays.SampleLevel(LinearClamp, uv, 0.0).rgb * amounts.w;
	}

	if (segments > 0u)
	{
		added += TrailLight(float2(id.xy) + 0.5, Depth.Load(int3(id.xy, 0)));
	}

	float3 c = base;

	if (amounts.z > 0.0)
	{
		const float3 haze = saturate(Bloom.SampleLevel(LinearClamp, uv, 0.0).rgb * amounts.z);
		c = 1.0 - (1.0 - c) * (1.0 - haze);
	}

	c = LookRollOff(c + added);
	Output[id.xy] = float4(LookToDisplay(c), frame.a);
}
