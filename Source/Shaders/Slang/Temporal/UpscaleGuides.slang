// Guides for the passes after an upscaler (RenderSettings::Upscaling). The scene renders
// smaller than the frame; the upscaler writes the frame's colour, and one fullscreen triangle
// brings the render-size depth, object id, velocity and normal to the frame's size for the
// passes after it (post, screen anti-aliasing, looks, world UI depth tests). Nearest texel,
// never a blend of two surfaces.
//
// UPSCALE_UI: the frame generator's UI layer instead, from the frame before and after the UI
// was drawn: where they differ the UI covers the pixel (alpha 1, its final colour), elsewhere
// it is clear. Exact for opaque UI; translucent UI is taken as opaque over the scene.
#include "Resources/DrawIndex.slang"

struct GuideConstants
{
	uint2 Source;
	uint2 Output;
};

[[vk::push_constant]] ConstantBuffer<GuideConstants> Constants;

#if UPSCALE_UI
[[vk::binding(0, 0)]] Texture2D<float4> Hudless;
[[vk::binding(1, 0)]] Texture2D<float4> Final;
#else
[[vk::binding(0, 0)]] Texture2D<float> ObjectId;
[[vk::binding(1, 0)]] Texture2D<float2> Velocity;
[[vk::binding(2, 0)]] Texture2D<float4> Normal;
[[vk::binding(3, 0)]] Texture2D<float> Depth;
#endif

struct VertexOutput
{
	float4 Position : SV_Position;
	float2 Uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	static const float2 positions[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };
	VertexOutput output;
	output.Position = float4(positions[vertexId], 0.0, 1.0);
	output.Uv = positions[vertexId] * 0.5 + 0.5;
	return output;
}

#if UPSCALE_UI
[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target0
{
	const int3 pixel = int3(int2(input.Position.xy + input.Uv * 0.0), 0);
	const float4 final = Final.Load(pixel);
	const float3 difference = abs(final.rgb - Hudless.Load(pixel).rgb);
	// RGBA8 frames: anything past a rounding step is the UI.
	const bool covered = max(difference.r, max(difference.g, difference.b)) > 0.5 / 255.0;
	return covered ? float4(final.rgb, 1.0) : float4(0.0, 0.0, 0.0, 0.0);
}
#else
struct GuideOutput
{
	float ObjectId : SV_Target0;
	float2 Velocity : SV_Target1;
	float4 Normal : SV_Target2;
	float Depth : SV_Depth;
};

[shader("fragment")]
GuideOutput fragmentMain(VertexOutput input)
{
	const float2 position = input.Position.xy + input.Uv * 0.0;
	const float2 scale = float2(Constants.Source) / float2(max(Constants.Output, uint2(1, 1)));
	const int3 pixel = int3(min(int2(position * scale), int2(Constants.Source) - 1), 0);
	GuideOutput output;
	output.ObjectId = ObjectId.Load(pixel);
	output.Velocity = Velocity.Load(pixel);
	output.Normal = Normal.Load(pixel);
	output.Depth = Depth.Load(pixel);
	return output;
}
#endif
