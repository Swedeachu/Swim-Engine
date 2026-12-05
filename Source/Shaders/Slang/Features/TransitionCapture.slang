// Engine::ScreenTransition's hold slots: copies the frame as it is (display-referred RGBA8).
struct CaptureConstants
{
	uint4 Size; // xy: size.
};

[[vk::push_constant]] ConstantBuffer<CaptureConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Size.x || id.y >= Constants.Size.y)
	{
		return;
	}

	Output[id.xy] = Color.Load(int3(id.xy, 0));
}
