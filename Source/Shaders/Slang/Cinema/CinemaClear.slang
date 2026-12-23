// Zeroes a buffer of float4.
RWStructuredBuffer<float4> Cleared;
[[vk::push_constant]] ConstantBuffer<uint4> Push;

[numthreads(256, 1, 1)] void computeMain(uint3 group: SV_GroupID, uint lane: SV_GroupIndex)
{
	const uint index = (group.y * 65535u + group.x) * 256u + lane;
	if (index < Push.x)
	{
		Cleared[index] = 0.0;
	}
}
