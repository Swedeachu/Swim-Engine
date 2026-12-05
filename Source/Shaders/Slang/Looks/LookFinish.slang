// The lens and curves of the editing looks (Engine::ScreenLooks), one pass:
//  - lens: the output point's radius r (1 at the corners) reads the frame at r (1 + k r^2)
//    (barrel k > 0, pincushion k < 0), scaled by the optics compensation so the corners stay
//    covered, with the edge warp pulling the border toward the centre (stretching it outward)
//    and the colour split growing with r^2 (red outward, blue inward);
//  - curves on the display encoding: levels, per-channel midtone bends, an S curve (or its
//    inverse) around the pivot, then the matte lift of the blacks.
#include "Looks/LookCommon.slang"

struct LookFinishConstants
{
	uint4 Size;		// xy: frame size; z: flags (1 lens, 2 curves).
	float4 Lens;	// k, compensation scale, edge warp, edge chromatic.
	float4 Center;	// xy: lens centre uv; z: aspect (width / height).
	float4 Levels;	// Black point, white point, contrast, pivot.
	float4 Bend;	// rgb bends; w: matte.
};

[[vk::push_constant]] ConstantBuffer<LookFinishConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] SamplerState LinearClamp;
[[vk::binding(2, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

float2 LensPoint(float2 uv, float scale)
{
	const float aspect = Constants.Center.z;
	const float2 p = (uv - Constants.Center.xy) * float2(aspect, 1.0);
	const float halfDiagonal = length(float2(aspect, 1.0)) * 0.5;
	const float r = length(p) / halfDiagonal;
	float f = 1.0 + Constants.Lens.x * r * r;
	f *= 1.0 - Constants.Lens.z * 0.45 * r * r * r;
	return Constants.Center.xy + p * (f * Constants.Lens.y * scale) / float2(aspect, 1.0);
}

float Curve(float x, float bend)
{
	const float4 levels = Constants.Levels;
	x = saturate((x - levels.x) / max(levels.y - levels.x, 1e-3));

	if (bend != 0.0)
	{
		x = pow(x, exp2(-bend));
	}

	const float c = levels.z;

	if (c != 0.0)
	{
		const float p = clamp(levels.w, 0.05, 0.95);
		const float e = c > 0.0 ? 1.0 + 2.0 * c : 1.0 / (1.0 - 2.0 * c);
		x = x < p ? p * pow(x / p, e) : 1.0 - (1.0 - p) * pow((1.0 - x) / (1.0 - p), e);
	}

	return Constants.Bend.w + x * (1.0 - Constants.Bend.w);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const float4 frame = Color.Load(int3(id.xy, 0));
	const float2 uv = (float2(id.xy) + 0.5) / float2(Constants.Size.xy);
	float3 c = frame.rgb;

	if ((Constants.Size.z & 1u) != 0u)
	{
		const float aspect = Constants.Center.z;
		const float2 p = (uv - Constants.Center.xy) * float2(aspect, 1.0);
		const float r2 = dot(p, p) / (dot(float2(aspect, 1.0), float2(aspect, 1.0)) * 0.25);
		const float split = Constants.Lens.w * r2;
		c.g = Color.SampleLevel(LinearClamp, LensPoint(uv, 1.0), 0.0).g;

		if (split > 0.0)
		{
			c.r = Color.SampleLevel(LinearClamp, LensPoint(uv, 1.0 + split), 0.0).r;
			c.b = Color.SampleLevel(LinearClamp, LensPoint(uv, 1.0 - split), 0.0).b;
		}
		else
		{
			const float3 s = Color.SampleLevel(LinearClamp, LensPoint(uv, 1.0), 0.0).rgb;
			c.r = s.r;
			c.b = s.b;
		}
	}

	if ((Constants.Size.z & 2u) != 0u)
	{
		c = float3(Curve(c.r, Constants.Bend.r), Curve(c.g, Constants.Bend.g), Curve(c.b, Constants.Bend.b));
	}

	Output[id.xy] = float4(c, frame.a);
}
