// Copies one GeometryHeap mesh (StandardVertex48 and 16- or 32-bit indices) into the ray
// tracing geometry pool: RtVertex records and 32-bit indices relative to the mesh's first
// vertex. One dispatch per submesh range; the first also converts the vertices.
#include "PathTracing/RtRecords.slang"

[[vk::binding(0, 0)]] StructuredBuffer<float> Vertices; // A GeometryHeap vertex page.
[[vk::binding(1, 0)]] StructuredBuffer<uint> Indices;	// A GeometryHeap index page.
[[vk::binding(2, 0)]] RWStructuredBuffer<RtVertex> PoolVertices;
[[vk::binding(3, 0)]] RWStructuredBuffer<uint> PoolIndices;

struct ImportConstants
{
	uint SourceVertex; // First vertex in the page.
	uint VertexCount;  // 0: indices only.
	uint SourceIndex;  // First index in the page (in IndexBytes units).
	uint IndexCount;
	uint IndexBytes; // 2 or 4.
	int IndexBias;	 // Added to each index (submesh vertex offset minus the mesh's).
	uint PoolVertex;
	uint PoolIndex;
};

[[vk::push_constant]] ConstantBuffer<ImportConstants> Constants;

static const uint StandardVertexFloats = 12;

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const ImportConstants c = Constants;
	const uint i = id.x;

	if (i < c.VertexCount)
	{
		const uint base = (c.SourceVertex + i) * StandardVertexFloats;
		float v[StandardVertexFloats];
		for (uint f = 0; f < StandardVertexFloats; ++f)
		{
			v[f] = Vertices[base + f];
		}
		RtVertex o;
		o.Position = float3(v[0], v[1], v[2]);
		const float3 normal = float3(v[3], v[4], v[5]);
		const float3 tangent = float3(v[6], v[7], v[8]);
		o.Normal = RtPackOct(dot(normal, normal) > 1.0e-12 ? normalize(normal) : float3(0.0, 1.0, 0.0));
		o.Tangent = RtPackOct(dot(tangent, tangent) > 1.0e-12 ? normalize(tangent) : float3(1.0, 0.0, 0.0));
		o.Uv = float2(v[10], v[11]);
		o.Material = RtVertexInstanceMaterial | (v[9] < 0.0 ? RtVertexTangentSign : 0u);
		PoolVertices[c.PoolVertex + i] = o;
	}

	if (i < c.IndexCount)
	{
		uint index;
		if (c.IndexBytes == 2)
		{
			const uint element = c.SourceIndex + i;
			const uint word = Indices[element >> 1];
			index = (element & 1u) != 0 ? (word >> 16) : (word & 0xFFFFu);
		}
		else
		{
			index = Indices[c.SourceIndex + i];
		}
		PoolIndices[c.PoolIndex + i] = uint(int(index) + c.IndexBias);
	}
}
