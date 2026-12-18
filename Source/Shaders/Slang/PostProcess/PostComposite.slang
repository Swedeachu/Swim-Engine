// Composite (items 73-74): exposure, bloom, grading, tone mapping and output encoding
// (Post::CompositeTexel). Compiled as SwimPostComposite (rgba8 SDR output) and
// SwimPostCompositeHdr (POST_OUTPUT_HDR=1, rgba16f HDR10/scRGB output). Bindings follow
// PostCompositeBindings. SwimPostCompositeRaster (POST_COMPOSITE_RASTER=1) draws the sRGB
// composite with one fullscreen triangle into a colour target instead (an image that takes no
// storage writes, such as a swapchain's).
#include "PostProcess/PostProcessRecords.slang"
#include "Resources/DrawIndex.slang"

#ifndef POST_COMPOSITE_RASTER
#define POST_COMPOSITE_RASTER 0
#endif

#ifndef POST_OUTPUT_HDR
#define POST_OUTPUT_HDR 0
#endif

struct CompositeConstants
{
	uint Width;
	uint Height;
	uint BloomWidth;
	uint BloomHeight;
};

[[vk::push_constant]] ConstantBuffer<CompositeConstants> Constants;
[[vk::binding(0, 0)]] Texture2D<float4> Source;
[[vk::binding(1, 0)]] Texture2D<float4> Bloom;
[[vk::binding(2, 0)]] StructuredBuffer<ExposureState> State;
[[vk::binding(3, 0)]] StructuredBuffer<PostParams> Params;
#if POST_COMPOSITE_RASTER
#elif POST_OUTPUT_HDR
[[vk::binding(4, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;
#else
[[vk::binding(4, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;
#endif

#if POST_COMPOSITE_RASTER
[shader("vertex")]
float4 vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS) : SV_Position
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	static const float2 positions[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };
	return float4(positions[vertexId], 0.0, 1.0);
}

[shader("fragment")]
float4 fragmentMain(float4 position : SV_Position) : SV_Target0
{
	const uint2 id = uint2(position.xy);
	const PostParams params = Params[0];
	float3 bloom = float3(0.0, 0.0, 0.0);
	if (params.BloomEnabled != 0)
	{
		bloom = PostTentUpsample(Bloom, Constants.BloomWidth, Constants.BloomHeight, id.x, id.y, Constants.Width, Constants.Height);
	}
	const float4 source = Source.Load(int3(int(id.x), int(id.y), 0));
	return PostCompositeTexel(params, State[0].Exposure, source, bloom, id.x, id.y);
}
#else
[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Width || id.y >= Constants.Height)
	{
		return;
	}
	const PostParams params = Params[0];
	float3 bloom = float3(0.0, 0.0, 0.0);
	if (params.BloomEnabled != 0)
	{
		bloom = PostTentUpsample(Bloom, Constants.BloomWidth, Constants.BloomHeight, id.x, id.y, Constants.Width, Constants.Height);
	}
	const float4 source = Source.Load(int3(int(id.x), int(id.y), 0));
	Output[id.xy] = PostCompositeTexel(params, State[0].Exposure, source, bloom, id.x, id.y);
}
#endif
