// Live views (Engine::LiveViews): the display-referred frame averaged down into the linear
// picture (Decode 1), then each mip from the one above it (Decode 0).
[[vk::binding(0, 0)]] Texture2D<float4> Source;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

struct ResolveConstants
{
	uint2 SourceSize;
	uint2 OutputSize;
	uint Factor; // Source texels to one of the output's, each way.
	uint Decode; // The source holds sRGB values.
};

[[vk::push_constant]] ConstantBuffer<ResolveConstants> Params;

float3 Linear(float3 c)
{
	return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Params.OutputSize))
	{
		return;
	}

	// Scaled rather than times the factor: an odd size does not halve evenly.
	const uint2 first = id.xy * Params.SourceSize / Params.OutputSize;
	float3 sum = 0.0;

	for (uint y = 0; y < Params.Factor; ++y)
	{
		for (uint x = 0; x < Params.Factor; ++x)
		{
			const uint2 at = min(first + uint2(x, y), Params.SourceSize - 1);
			const float3 texel = Source.Load(int3(at, 0)).rgb;
			sum += Params.Decode != 0 ? Linear(saturate(texel)) : texel;
		}
	}

	Output[id.xy] = float4(sum / float(Params.Factor * Params.Factor), 1.0);
}
