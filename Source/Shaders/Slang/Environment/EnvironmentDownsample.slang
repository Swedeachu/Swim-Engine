// Cube mip generation (item 61): each destination texel is the 2x2 box average of
// the same face one mip up. One dispatch covers every face: z is the layer of the
// array views (the faces of one cube). Mirrors Environment::CubeImage::GenerateMips; bindings
// follow EnvironmentDownsampleBindings.
struct DownsampleConstants
{
	uint Size;		// Destination face size.
	uint SlotsLow;	// SlotCount > 0: cube slots, 4 bits each (slots 0..7 here, 8..15 in SlotsHigh);
	uint SlotsHigh; // z = slot index * 6 + face, layer = slot * 6 + face (several cubes in one dispatch).
	uint SlotCount; // 0: z is the layer.
};

uint DownsampleLayer(uint z)
{
	if (Constants.SlotCount == 0)
	{
		return z;
	}
	const uint index = z / 6u;
	const uint packed = index < 8u ? Constants.SlotsLow : Constants.SlotsHigh;
	return ((packed >> ((index & 7u) * 4u)) & 15u) * 6u + z % 6u;
}

[[vk::push_constant]] ConstantBuffer<DownsampleConstants> Constants;
[[vk::binding(0, 0)]] Texture2DArray<float4> Source;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> Destination;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Size || id.y >= Constants.Size)
	{
		return;
	}
	const uint layer = DownsampleLayer(id.z);
	const int2 base = int2(id.xy) * 2;
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	for (int dy = 0; dy < 2; ++dy)
	{
		for (int dx = 0; dx < 2; ++dx)
		{
			sum += Source.Load(int4(base.x + dx, base.y + dy, int(layer), 0));
		}
	}
	Destination[uint3(id.xy, layer)] = sum * 0.25;
}
