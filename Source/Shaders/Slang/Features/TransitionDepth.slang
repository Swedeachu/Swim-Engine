// Engine::ScreenTransition's depth for transitions that read FromDepth: the frame's reverse-Z
// depth (infinite far plane) as view distance in metres, near / depth; the sky (and every
// texel when Size.z is 1: no depth to read) is 1e6.
struct TransitionDepthConstants
{
	uint4 Size;	   // xy: output size; z: 1 = fill with the far value.
	float4 Params; // x: the projection's near plane.
};

[[vk::push_constant]] ConstantBuffer<TransitionDepthConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float> Depth;
[[vk::binding(1, 0)]] [[vk::image_format("r32f")]] RWTexture2D<float> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const float d = Constants.Size.z != 0u ? 0.0 : Depth.Load(int3(id.xy, 0));
	Output[id.xy] = d > 0.0 ? min(Constants.Params.x / d, 1e6) : 1e6;
}
