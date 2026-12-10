// One-sample depth for occlusion tests from a multisampled depth prepass: each pixel keeps the
// farthest of its samples (reverse-Z: the smallest value), so the hierarchical depth built
// from it stays a conservative "nothing is farther than this" bound, as with one sample.
struct MsaaDepthConstants
{
	uint Width;
	uint Height;
};

[[vk::push_constant]] ConstantBuffer<MsaaDepthConstants> Constants;
[[vk::binding(0, 0)]] Texture2DMS<float> Depth;
[[vk::binding(1, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Width || id.y >= Constants.Height)
	{
		return;
	}

	uint width = 0;
	uint height = 0;
	uint samples = 1;
	Depth.GetDimensions(width, height, samples);
	const int2 pixel = int2(id.xy);
	float farthest = Depth.Load(pixel, 0);

	for (uint s = 1; s < samples; ++s)
	{
		farthest = min(farthest, Depth.Load(pixel, int(s)));
	}

	Output[id.xy] = farthest;
}
