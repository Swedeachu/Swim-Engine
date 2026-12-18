// Texel detail, first half: the voxel albedo at the output resolution. One unjittered ray per
// output pixel finds the voxel surface the frame shows there and samples its texel, so texture
// edges land on output pixels and hold still from frame to frame (the denoised frame was traced
// at a lower, jittered resolution). PathTraceDetailApply puts the detail on the frame.

#include "PathTracing/RtRecords.slang"

[[vk::binding(0, 0)]] RaytracingAccelerationStructure Scene;
[[vk::binding(1, 0)]] StructuredBuffer<RtVertex> RtVertices;
[[vk::binding(2, 0)]] StructuredBuffer<uint> RtIndices;
[[vk::binding(3, 0)]] StructuredBuffer<RtInstanceRecord> RtInstances;
[[vk::binding(4, 0)]] StructuredBuffer<RtPaletteEntry> Palette;
[[vk::binding(5, 0)]] Texture2DArray<float4> VoxelTextures;
[[vk::binding(6, 0)]] SamplerState PointSampler;
[[vk::binding(7, 0)]] Texture2D<float> Depth; // The output-size depth.
// rgb: albedo; a: 0 without a voxel texel, else DetailSurfaceKey (the face's axis and distance).
[[vk::binding(8, 0)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> Albedo;

struct DetailConstants
{
	float4 InverseViewProjection[4]; // Rows; unjittered.
	float4 CameraPosition;
	uint Width;
	uint Height;
	uint Reserved0;
	uint Reserved1;
};

[[vk::push_constant]] ConstantBuffer<DetailConstants> Constants;

float3 Unproject(float2 ndc, float depth)
{
	const float4 p = float4(ndc, depth, 1.0);
	const DetailConstants c = Constants;
	const float4 w = float4(dot(c.InverseViewProjection[0], p), dot(c.InverseViewProjection[1], p), dot(c.InverseViewProjection[2], p),
		dot(c.InverseViewProjection[3], p));
	return w.xyz / w.w;
}

float4 UnpackRgba8(uint v)
{
	return float4(float(v & 0xFFu), float((v >> 8) & 0xFFu), float((v >> 16) & 0xFFu), float(v >> 24)) / 255.0;
}

struct VoxelTexel
{
	float4 Color;
	bool Voxel;
	uint Axis; // The face's dominant axis (0 x, 1 y, 2 z).
};

// The face's axis and the distance in one float: PathTraceDetailApply blurs within a face only.
float DetailSurfaceKey(uint axis, float t)
{
	return float(axis + 1u) * 65536.0 + min(t, 60000.0);
}

VoxelTexel FetchTexel(uint instanceId, uint primitive, float2 barycentrics, float3x4 objectToWorld, float3 direction, float footprint)
{
	VoxelTexel result;
	result.Color = float4(0.0, 0.0, 0.0, 0.0);
	const RtInstanceRecord instance = RtInstances[instanceId];
	result.Voxel = (instance.Flags & RtInstanceFlagVoxel) != 0;
	if (!result.Voxel)
	{
		return result;
	}

	RtVertex v[3];
	for (uint k = 0; k < 3; ++k)
	{
		v[k] = RtVertices[instance.VertexBase + RtIndices[instance.IndexBase + primitive * 3 + k]];
	}
	const float3 bary = float3(1.0 - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y);
	const float2 uv = v[0].Uv * bary.x + v[1].Uv * bary.y + v[2].Uv * bary.z;
	const RtPaletteEntry entry = Palette[instance.Material + (v[0].Material & 0xFFFFFFu)];

	const float3 p0 = mul(objectToWorld, float4(v[0].Position, 1.0));
	const float3 dp1 = mul(objectToWorld, float4(v[1].Position, 1.0)) - p0;
	const float3 dp2 = mul(objectToWorld, float4(v[2].Position, 1.0)) - p0;
	const float2 duv1 = v[1].Uv - v[0].Uv;
	const float2 duv2 = v[2].Uv - v[0].Uv;
	uint width;
	uint height;
	uint layers;
	uint levels;
	VoxelTextures.GetDimensions(0, width, height, layers, levels);
	const float3 normal = cross(dp1, dp2);
	const float3 axes = abs(normal);
	result.Axis = axes.x >= axes.y && axes.x >= axes.z ? 0u : axes.y >= axes.z ? 1u : 2u;
	const float uvPerWorld = sqrt(abs(duv1.x * duv2.y - duv1.y * duv2.x) / max(length(normal), 1.0e-12));
	const float cosine = max(abs(dot(normalize(normal), direction)), 0.05);
	const float texels = footprint * uvPerWorld * float(max(width, height)) * rsqrt(cosine);
	const float layer = float(entry.Layer & 0xFFFFu);
	// Along the slant a pixel spans 1 / cosine more texels than across it: magnified only when
	// both are under a texel, else the mips (a grazing face would shimmer).
	const float slanted = footprint * uvPerWorld * float(max(width, height)) / cosine;
	if (slanted < 1.0 && footprint > 0.0)
	{
		// Magnified: texel edges a pixel wide (the four nearest texels, blended over the last
		// pixel before each edge), so they neither stair-step nor crawl as the view moves.
		const float2 size = float2(width, height);
		const float2 position = uv * size - 0.5;
		const float2 cell = floor(position);
		const float2 blend = saturate((frac(position) - 0.5) / max(slanted, 1.0e-3) + 0.5);
		const int2 wrap = int2(width, height);
		const int2 c0 = ((int2(cell) % wrap) + wrap) % wrap;
		const int2 c1 = (c0 + 1) % wrap;
		const float4 t00 = VoxelTextures.Load(int4(c0.x, c0.y, int(layer), 0));
		const float4 t10 = VoxelTextures.Load(int4(c1.x, c0.y, int(layer), 0));
		const float4 t01 = VoxelTextures.Load(int4(c0.x, c1.y, int(layer), 0));
		const float4 t11 = VoxelTextures.Load(int4(c1.x, c1.y, int(layer), 0));
		result.Color = lerp(lerp(t00, t10, blend.x), lerp(t01, t11, blend.x), blend.y);
	}
	else
	{
		const float lod = clamp(log2(max(texels, 1.0e-8)), 0.0, float(levels - 1));
		result.Color = VoxelTextures.SampleLevel(PointSampler, float3(uv, layer), lod);
	}
	if ((entry.Layer & RtPaletteTinted) != 0)
	{
		result.Color.rgb *= UnpackRgba8(v[0].Tangent).rgb;
	}
	return result;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const DetailConstants c = Constants;
	const uint2 pixel = id.xy;
	if (pixel.x >= c.Width || pixel.y >= c.Height)
	{
		return;
	}

	Albedo[pixel] = float4(0.0, 0.0, 0.0, 0.0);

	// The depth is the jittered frame's, brought to this size: its edges move from frame to
	// frame. The ray itself is unjittered and traced in full, so its texel holds still; the
	// depth around it only says whether something outside the scene (an entity, particles)
	// covers the pixel.
	float nearest = 0.0;
	float farthest = 1.0;
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			const int2 p = clamp(int2(pixel) + int2(x, y), int2(0, 0), int2(c.Width - 1, c.Height - 1));
			const float d = Depth[p];
			nearest = max(nearest, d);
			farthest = min(farthest, d);
		}
	}
	if (nearest <= 0.0)
	{
		return;
	}

	const float2 ndc = float2((float(pixel.x) + 0.5) / float(c.Width) * 2.0 - 1.0, 1.0 - (float(pixel.y) + 0.5) / float(c.Height) * 2.0);
	const float3 camera = c.CameraPosition.xyz;
	const float3 direction = normalize(Unproject(ndc, 1.0) - camera);
	const float spread = length(normalize(Unproject(ndc + float2(0.0, 2.0 / float(c.Height)), 1.0) - camera) - direction);
	const float nearDistance = length(Unproject(ndc, nearest) - camera);
	const float farDistance = farthest > 0.0 ? length(Unproject(ndc, farthest) - camera) : 1.0e6;

	RayDesc ray;
	ray.Origin = camera;
	ray.Direction = direction;
	ray.TMin = 0.0;
	ray.TMax = min(farDistance * 1.01 + 0.05, 1.0e6);
	RayQuery<RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> q;
	q.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, ray);
	while (q.Proceed())
	{
		if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
		{
			const VoxelTexel texel = FetchTexel(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(),
				q.CandidateObjectToWorld3x4(), direction, 0.0);
			if (!texel.Voxel || texel.Color.a >= 0.5)
			{
				q.CommitNonOpaqueTriangleHit();
			}
		}
	}

	// Only the surface the raster depth shows: entities, particles and anything else outside the
	// scene keep the frame as it is.
	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
	{
		return;
	}

	const float t = q.CommittedRayT();
	// Nearer than everything the frame shows here: in front of it, so not its surface (water,
	// ice and glass cover what is behind them).
	if (t < nearDistance * 0.99 - 0.05)
	{
		return;
	}
	const VoxelTexel texel = FetchTexel(q.CommittedInstanceID(), q.CommittedPrimitiveIndex(), q.CommittedTriangleBarycentrics(),
		q.CommittedObjectToWorld3x4(), direction, t * spread);
	if (texel.Voxel)
	{
		Albedo[pixel] = float4(texel.Color.rgb, DetailSurfaceKey(texel.Axis, t));
	}
}
