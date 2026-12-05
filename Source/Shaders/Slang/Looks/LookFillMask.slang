// A one-texel World render mask for looks passes that bind a mask on frames without one
// (Engine::ScreenLooks).
[[vk::binding(0, 0)]] [[vk::image_format("r32ui")]] RWTexture2D<uint> Output;

[shader("compute")]
[numthreads(1, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	Output[id.xy] = 0u;
}
