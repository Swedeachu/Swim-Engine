// The path tracer (PathTracingPlan section 5): inline ray queries in compute over the ray
// tracing scene (RtScene). One path per pixel per sample:
//   - the camera ray is traced through the same jittered pixel position the rasterizer used;
//     where its hit disagrees with the raster depth, the pixel keeps the raster colour (geometry
//     with no ray tracing data, sky);
//   - next-event estimation at every vertex: directional lights as cones (soft sun shadows),
//     local lights by resampled importance sampling over LightCandidates (ReSTIR DI's initial
//     step) with the previous frame's reservoir reused at the first vertex (temporal ReSTIR);
//   - BSDF sampling: a one-sample mixture of cosine diffuse and visible-normal GGX, evaluated with
//     the full Standard PBR BRDF, so raster and path traced materials agree;
//   - emissive surfaces add their emission when hit, the sky (the environment cube) on a miss;
//   - Russian roulette after the first bounce, a luminance clamp on indirect light.
#include "Environment/EnvironmentCommon.slang"
#include "Lights/GpuLightRecords.slang"
#include "Materials/StandardMaterialParameters.slang"
#include "Materials/StandardPbr.slang"
#include "PathTracing/RtRecords.slang"
#include "Features/RainSurface.slang"
#include "Features/WaterSurface.slang"
#include "Features/LandSurface.slang"
#include "Features/PaintSurface.slang"

struct PathTraceView
{
	float4 InverseViewProjection[4]; // Rows; unjittered. To places as seen from the camera (it is the origin).
	float4 CameraPosition;			 // xyz; w: environment rotation.
	float4 Jitter;					 // xy: the raster's NDC jitter; zw: rain wetness, puddles.
	float4 Ambient;					 // rgb: constant ambient (RenderSettings::Ambient); w: environment intensity.
	uint Width;
	uint Height;
	uint Frame;
	uint MaxBounces;
	uint SamplesPerPixel;
	uint LightCandidates;
	uint Flags;
	uint DebugView;
	float IndirectClamp;
	float SunAngularRadius;
	float RayDistance;
	float SkyIntensity;
	uint MaxLightHistory;
	uint EnvironmentMip;
	float RainRate;
	float RainSeconds;
	float TextureBias;
	float CameraStep;
	float Reserved0;
	float Reserved1;
};

static const uint PathTraceFlagKeepRaster = 1u << 0;
static const uint PathTraceFlagTemporalLights = 1u << 1;
static const uint PathTraceFlagReference = 1u << 2;
static const uint PathTraceFlagLightHistory = 1u << 3; // The previous reservoirs are valid.
static const uint PathTraceFlagVoxelSurfaceMaps = 1u << 4; // VoxelSurface and VoxelNormal hold the voxel layers' maps.

static const uint DebugNone = 0;
static const uint DebugAlbedo = 1;
static const uint DebugNormal = 2;
static const uint DebugCoverage = 3;
static const uint DebugDirect = 4;
static const uint DebugIndirect = 5;

[[vk::binding(0, 0)]] RaytracingAccelerationStructure Scene;
[[vk::binding(1, 0)]] StructuredBuffer<RtVertex> RtVertices;
[[vk::binding(2, 0)]] StructuredBuffer<uint> RtIndices;
[[vk::binding(3, 0)]] StructuredBuffer<RtInstanceRecord> RtInstances;
[[vk::binding(4, 0)]] StructuredBuffer<StandardMaterialRows> Materials;
[[vk::binding(5, 0)]] StructuredBuffer<GpuLightRecord> Lights;
[[vk::binding(6, 0)]] StructuredBuffer<GpuLightHeader> LightHeader;
[[vk::binding(7, 0)]] TextureCube<float4> Environment;
[[vk::binding(8, 0)]] SamplerState LinearSampler;
[[vk::binding(9, 0)]] SamplerState PointSampler;
[[vk::binding(10, 0)]] Texture2D<float> Depth;
[[vk::binding(11, 0)]] Texture2D<float4> Velocity;
[[vk::binding(12, 0)]] StructuredBuffer<PathTraceView> Views;
[[vk::binding(13, 0)]] Texture2DArray<float4> VoxelTextures;
[[vk::binding(14, 0)]] StructuredBuffer<RtPaletteEntry> Palette;
[[vk::binding(15, 0)]] StructuredBuffer<uint4> PreviousReservoirs;
[[vk::binding(16, 0)]] RWStructuredBuffer<uint4> Reservoirs;
[[vk::binding(17, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Radiance; // rgb: radiance; a: 1 traced, 0 keeps the raster colour.
[[vk::binding(18, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Surface;	 // xyz: shading normal; w: distance to the first hit (0: none).
[[vk::binding(19, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> DiffuseAlbedo;	 // The denoiser's guides: the first hit's diffuse
[[vk::binding(20, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> SpecularAlbedo;	 // and directional specular reflectance, and its
[[vk::binding(21, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> NormalRoughness; // shading normal with the roughness in a.
// Voxel surface maps (PathTraceFlagVoxelSurfaceMaps): metallic, emissive strength and roughness in rgb; tangent-space normals.
[[vk::binding(22, 0)]] Texture2DArray<float4> VoxelSurface;
[[vk::binding(23, 0)]] Texture2DArray<float4> VoxelNormal;
// The denoiser's specular guide: world-space distance from the first hit to its reflection's hit.
[[vk::binding(24, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> SpecularHitDistance;
// The raster frame, for the denoiser's guides where it is kept (beyond the traced scene).
[[vk::binding(25, 0)]] Texture2D<float4> RasterColor;
[[vk::binding(26, 0)]] Texture2D<float4> RasterNormal; // World shading normal; a: roughness.

// Which lights matter from here (GuideLights in FrameRendererPathTracing.cpp): [0] picks, [1] local
// lights, [2] last frame's lights; then the picks, every light's chance, and where last frame's went.
[[vk::binding(27, 0)]] StructuredBuffer<uint> LightGuide;

// A surface map's full emissive strength glows like a light level 15 block of the palette.
static const float VoxelEmissiveMapScale = 6.0;
[[vk::binding(0, 1)]] SamplerState Samplers[];
[[vk::binding(1, 1)]] Texture2D<float4> Textures[];

// ---- Random numbers ---------------------------------------------------------------------

uint PcgHash(uint v)
{
	const uint state = v * 747796405u + 2891336453u;
	const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

struct Rng
{
	uint State;

	[mutating] float Next()
	{
		State = PcgHash(State);
		return float(State >> 8) * (1.0 / 16777216.0);
	}

	[mutating] float2 Next2()
	{
		return float2(Next(), Next());
	}
};

Rng MakeRng(uint2 pixel, uint frame, uint sample)
{
	Rng rng;
	rng.State = PcgHash(pixel.x + PcgHash(pixel.y + PcgHash(frame * 16u + sample)));
	return rng;
}

// ---- Geometry ---------------------------------------------------------------------------

float Luminance(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float3 TransformPoint(float3x4 m, float3 p)
{
	return mul(m, float4(p, 1.0));
}

float3 TransformDirection(float3x4 m, float3 d)
{
	return mul((float3x3)m, d);
}

// "A Fast and Robust Method for Avoiding Self-Intersection" (Waechter and Binder, Ray Tracing Gems ch. 6).
float3 OffsetRay(float3 p, float3 n)
{
	const float origin = 1.0 / 32.0;
	const float floatScale = 1.0 / 65536.0;
	const float intScale = 256.0;
	const int3 offset = int3(intScale * n);
	const float3 pi = float3(asfloat(asint(p.x) + (p.x < 0 ? -offset.x : offset.x)), asfloat(asint(p.y) + (p.y < 0 ? -offset.y : offset.y)),
		asfloat(asint(p.z) + (p.z < 0 ? -offset.z : offset.z)));
	const float3 fine = float3(abs(p.x) < origin ? p.x + floatScale * n.x : pi.x, abs(p.y) < origin ? p.y + floatScale * n.y : pi.y,
		abs(p.z) < origin ? p.z + floatScale * n.z : pi.z);
	// It steps by each axis' own precision: next to nothing upwards from a road at height 0 far out
	// in the world, where the errors of the other two axes put the start below the road (black specks).
	const float least = 4.0e-4 + 4.0e-6 * max(abs(p.x), max(abs(p.y), abs(p.z)));
	return dot(fine - p, n) < least ? p + n * least : fine;
}

void BuildBasis(float3 n, out float3 t, out float3 b)
{
	const float s = n.z >= 0.0 ? 1.0 : -1.0;
	const float a = -1.0 / (s + n.z);
	const float c = n.x * n.y * a;
	t = float3(1.0 + s * n.x * n.x * a, s * c, -s * n.x);
	b = float3(c, s + n.y * n.y * a, -n.y);
}

float4 UnpackRgba8(uint v)
{
	return float4(float(v & 0xFFu), float((v >> 8) & 0xFFu), float((v >> 16) & 0xFFu), float(v >> 24)) / 255.0;
}

struct TriangleFetch
{
	RtVertex V[3];
	float3 Bary;
	RtInstanceRecord Instance;
};

TriangleFetch FetchTriangle(uint instanceId, uint primitive, float2 barycentrics)
{
	TriangleFetch f;
	f.Instance = RtInstances[instanceId];
	for (uint k = 0; k < 3; ++k)
	{
		const uint index = RtIndices[f.Instance.IndexBase + primitive * 3 + k];
		f.V[k] = RtVertices[f.Instance.VertexBase + index];
	}
	f.Bary = float3(1.0 - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y);
	return f;
}

float2 FetchUv(TriangleFetch f)
{
	return f.V[0].Uv * f.Bary.x + f.V[1].Uv * f.Bary.y + f.V[2].Uv * f.Bary.z;
}

// ---- Materials --------------------------------------------------------------------------

struct HitSurface
{
	float3 Position;
	float3 GeometricNormal; // World, facing the ray's origin.
	float3 Normal;			// Shading normal, same hemisphere as GeometricNormal.
	float3 BaseColor;
	float Metallic;
	float Roughness; // Perceptual.
	float3 Emission;
	float Alpha;
	bool Masked; // The alpha test rejected the texel.
	bool Screen; // Shows a live view (StandardMaterialFlagScreen).
};

// The mip of a texture on a surface with `spread` uv units to the ray's footprint.
float MipFor(uint texture, float spread, float bias)
{
	uint width;
	uint height;
	uint levels;
	Textures[NonUniformResourceIndex(texture)].GetDimensions(0, width, height, levels);
	return clamp(log2(max(spread * float(max(width, height)), 1.0e-8)) + bias, 0.0, float(levels - 1));
}

float4 SampleBindless(StandardMaterialParameters m, uint texture, float2 uv, float lod)
{
	return Textures[NonUniformResourceIndex(texture)].SampleLevel(Samplers[NonUniformResourceIndex(StandardMaterialSamplerIndex(m))], uv, lod);
}

// The alpha of a candidate triangle (alpha-tested instances, the candidate loop).
bool PassesAlpha(uint instanceId, uint primitive, float2 barycentrics)
{
	const TriangleFetch f = FetchTriangle(instanceId, primitive, barycentrics);
	const float2 uv = FetchUv(f);
	if ((f.Instance.Flags & RtInstanceFlagVoxel) != 0)
	{
		const RtPaletteEntry entry = Palette[f.Instance.Material + (f.V[0].Material & 0xFFFFFFu)];
		if ((entry.Layer & RtPaletteAlphaTest) == 0)
		{
			return true;
		}
		return VoxelTextures.SampleLevel(PointSampler, float3(uv, float(entry.Layer & 0xFFFFu)), 0).a >= 0.5;
	}
	float4 rows[7] = Materials[f.Instance.Material].Rows;
	const StandardMaterialParameters m = StandardMaterialFromRows(rows);
	if ((m.Flags & StandardMaterialFlagAlphaMask) == 0)
	{
		return true;
	}
	const float alpha = m.BaseColorFactor.a * SampleBindless(m, m.BaseColorTexture, uv, 0.0).a;
	return alpha >= m.AlphaCutoff;
}

// footprint: the width of the ray's cone at the hit, in world units (voxel textures pick their
// mip from it, as the rasterizer's derivatives would); lod: the mip of other materials.
HitSurface ResolveHit(TriangleFetch f, float3x4 objectToWorld, float3x4 worldToObject, float3 origin, float3 direction, float t,
	bool frontFace, float lod, float footprint)
{
	HitSurface s;
	s.Position = origin + direction * t;
	const float3 p0 = TransformPoint(objectToWorld, f.V[0].Position);
	const float3 p1 = TransformPoint(objectToWorld, f.V[1].Position);
	const float3 p2 = TransformPoint(objectToWorld, f.V[2].Position);
	s.Position = p0 * f.Bary.x + p1 * f.Bary.y + p2 * f.Bary.z; // Closer to the triangle than along the ray.
	float3 geometric = normalize(cross(p1 - p0, p2 - p0));
	const float3 objectNormal = RtUnpackOct(f.V[0].Normal) * f.Bary.x + RtUnpackOct(f.V[1].Normal) * f.Bary.y + RtUnpackOct(f.V[2].Normal) * f.Bary.z;
	float3 normal = normalize(mul(objectNormal, (float3x3)worldToObject));
	if (dot(geometric, direction) > 0.0)
	{
		geometric = -geometric;
	}
	if (dot(normal, geometric) < 0.0)
	{
		normal = -normal;
	}
	s.GeometricNormal = geometric;
	const float2 uv = FetchUv(f);
	s.Masked = false;
	s.Screen = false;

	if ((f.Instance.Flags & RtInstanceFlagVoxel) != 0)
	{
		const RtPaletteEntry entry = Palette[f.Instance.Material + (f.V[0].Material & 0xFFFFFFu)];
		const float layer = float(entry.Layer & 0xFFFFu);
		// World-space edges against texture-space edges: the texels per world unit along each axis.
		const float2 duv1 = f.V[1].Uv - f.V[0].Uv;
		const float2 duv2 = f.V[2].Uv - f.V[0].Uv;
		const float3 dp1 = p1 - p0;
		const float3 dp2 = p2 - p0;
		uint width;
		uint height;
		uint layers;
		uint levels;
		VoxelTextures.GetDimensions(0, width, height, layers, levels);
		const float uvPerWorld = sqrt(abs(duv1.x * duv2.y - duv1.y * duv2.x) / max(length(cross(dp1, dp2)), 1.0e-12));
		// The footprint stretches along the surface at grazing angles; the geometric mean of both axes.
		const float cosine = max(abs(dot(geometric, direction)), 0.05);
		const float texels = footprint * uvPerWorld * float(max(width, height)) * rsqrt(cosine);
		const float voxelLod = clamp(log2(max(texels, 1.0e-8)), 0.0, float(levels - 1));
		float4 texel = VoxelTextures.SampleLevel(PointSampler, float3(uv, layer), voxelLod);
		if ((entry.Layer & RtPaletteTinted) != 0)
		{
			texel.rgb *= UnpackRgba8(f.V[0].Tangent).rgb;
		}
		s.Normal = normal;
		s.BaseColor = texel.rgb;
		s.Alpha = texel.a;
		s.Metallic = entry.Metallic;
		s.Roughness = entry.Roughness;
		s.Emission = texel.rgb * entry.Emission;

		if ((Views[0].Flags & PathTraceFlagVoxelSurfaceMaps) != 0 && (entry.Layer & RtPaletteNoSurfaceMaps) == 0)
		{
			const float4 mer = VoxelSurface.SampleLevel(PointSampler, float3(uv, layer), voxelLod);
			s.Metallic = mer.r;
			s.Roughness = mer.b;
			// The map masks the glowing texels; blocks whose map has none keep their light level.
			s.Emission = mer.g > 0.0 ? texel.rgb * (mer.g * max(entry.Emission, VoxelEmissiveMapScale)) : s.Emission;
			const float3 tangentNormal = VoxelNormal.SampleLevel(PointSampler, float3(uv, layer), voxelLod).xyz * 2.0 - 1.0;
			const float det = duv1.x * duv2.y - duv1.y * duv2.x;
			if (abs(det) > 1.0e-12)
			{
				float3 tangent = (dp1 * duv2.y - dp2 * duv1.y) / det;
				float3 bitangent = (dp2 * duv1.x - dp1 * duv2.x) / det;
				tangent = normalize(tangent - normal * dot(normal, tangent) + float3(1.0e-20, 0.0, 0.0));
				bitangent = normalize(bitangent - normal * dot(normal, bitangent) + float3(0.0, 1.0e-20, 0.0));
				const float3 mapped = normalize(tangent * tangentNormal.x + bitangent * tangentNormal.y + normal * max(tangentNormal.z, 0.0));
				s.Normal = dot(mapped, -direction) > 0.0 ? mapped : normal;
			}
		}
		return s;
	}

	float4 rows[7] = Materials[f.Instance.Material].Rows;
	const StandardMaterialParameters m = StandardMaterialFromRows(rows);
	StandardPbrTexels texels;
	// The footprint on the surface in uv units, longer at grazing angles (the mean of both axes).
	const float2 euv1 = f.V[1].Uv - f.V[0].Uv;
	const float2 euv2 = f.V[2].Uv - f.V[0].Uv;
	const float worldFootprint = footprint * rsqrt(max(abs(dot(geometric, direction)), 0.05));
	const float spread = worldFootprint * sqrt(abs(euv1.x * euv2.y - euv1.y * euv2.x) / max(length(cross(p1 - p0, p2 - p0)), 1.0e-12));
	const float bias = lod < -50.0 ? lod + 100.0 : lod; // Below -50: the camera's own ray (see computeMain).
	const float colorLod = MipFor(m.BaseColorTexture, spread, bias);
	texels.BaseColor = SampleBindless(m, m.BaseColorTexture, uv, colorLod);
	if ((m.Flags & StandardMaterialFlagLand) != 0)
	{
		const LandMix land = LandOn(s.Position, normal, length(s.Position - Views[0].CameraPosition.xyz));
		const float landLod = MipFor(m.BaseColorTexture, worldFootprint / max(m.AlphaCutoff, 0.01), bias);
		float3 color = float3(0.0, 0.0, 0.0);
		for (int plane = 0; plane < 3; ++plane)
		{
			if (land.Planes[plane] > 0.0)
			{
				color += land.Planes[plane] * lerp(SampleBindless(m, m.BaseColorTexture, LandUv(s.Position, plane, m.AlphaCutoff, false), landLod).rgb,
					SampleBindless(m, m.BaseColorTexture, LandUv(s.Position, plane, m.AlphaCutoff, true), max(landLod - 2.1, 0.0)).rgb, land.Large);
			}
		}
		texels.BaseColor.rgb = color * land.Shade;
	}
	texels.MetallicRoughness = SampleBindless(m, m.MetallicRoughnessTexture, uv, MipFor(m.MetallicRoughnessTexture, spread, max(bias, 0.0))).rgb;
	texels.HasNormal = m.NormalTexture != 0;
	texels.TangentNormal = texels.HasNormal ? SampleBindless(m, m.NormalTexture, uv, MipFor(m.NormalTexture, spread, max(bias, 0.35))).rgb * 2.0 - 1.0 : float3(0.0, 0.0, 1.0);
	texels.Occlusion = 1.0; // Traced visibility replaces baked occlusion.
	texels.Emissive = SampleBindless(m, m.EmissiveTexture, uv, MipFor(m.EmissiveTexture, spread, bias)).rgb;
	const float3 objectTangent = RtUnpackOct(f.V[0].Tangent) * f.Bary.x + RtUnpackOct(f.V[1].Tangent) * f.Bary.y + RtUnpackOct(f.V[2].Tangent) * f.Bary.z;
	float3 tangent = TransformDirection(objectToWorld, objectTangent);
	tangent = normalize(tangent - normal * dot(normal, tangent) + float3(1.0e-20, 0.0, 0.0));
	const float sign = (f.V[0].Material & RtVertexTangentSign) != 0 ? -1.0 : 1.0;
	const float3 bitangent = cross(normal, tangent) * sign;
	// The normal already faces the viewer, so the material sees a front face.
	StandardPbrSurface surface = StandardPbrResolve(m, texels, normal, tangent, bitangent, true);
	if (texels.HasNormal)
	{
		// Bumps too fine for the ray are averaged into a shorter normal: what they lose in shape the
		// surface gains in roughness (Toksvig), or wet asphalt glitters like broken glass.
		const float len = clamp(length(texels.TangentNormal), 0.3, 1.0);
		const float spreadOut = min((1.0 - len * len) / (len * (3.0 - len * len)) * m.NormalScale * m.NormalScale, 0.3);
		const float alpha = surface.PerceptualRoughness * surface.PerceptualRoughness;
		surface.PerceptualRoughness = sqrt(sqrt(saturate(alpha * alpha + spreadOut)));
	}
	if ((m.Flags & StandardMaterialFlagCarPaint) != 0)
	{
		// `lod` is counted in texels of the palette texture.
		surface.BaseColor = PaintOnSurface(surface.BaseColor, texels.MetallicRoughness.r, m.EmissiveShade, surface.Normal, -direction, uv, exp2(colorLod) / 512.0);
	}
	if ((m.Flags & StandardMaterialFlagWater) != 0)
	{
		const WaterSurface water = WaterOnSurface(surface.BaseColor, surface.PerceptualRoughness, surface.Normal, tangent, bitangent, uv, Views[0].RainSeconds,
			m.NormalScale, m.AlphaCutoff, length(s.Position - Views[0].CameraPosition.xyz));
		surface.BaseColor = water.BaseColor;
		surface.PerceptualRoughness = water.Roughness;
		surface.Normal = water.Normal;
	}
	if (Views[0].Jitter.z > 0.0 && (m.Flags & (StandardMaterialFlagRainWorld | StandardMaterialFlagRainBody)) != 0)
	{
		const RainWet wet = RainOnSurface(surface.BaseColor, surface.PerceptualRoughness, surface.Normal, surface.Metallic, 1.0, normal, s.Position, uv,
			(m.Flags & StandardMaterialFlagRainBody) != 0, float4(Views[0].Jitter.z, Views[0].RainRate, Views[0].RainSeconds, Views[0].Jitter.w),
			length(s.Position - Views[0].CameraPosition.xyz));
		surface.BaseColor = wet.BaseColor;
		surface.PerceptualRoughness = wet.Roughness;
		surface.Normal = wet.Normal;
	}
	s.Normal = dot(surface.Normal, geometric) > 0.0 ? surface.Normal : normal;
	s.BaseColor = surface.BaseColor;
	s.Metallic = surface.Metallic;
	s.Roughness = surface.PerceptualRoughness;
	s.Emission = surface.Emissive;
	s.Screen = (m.Flags & StandardMaterialFlagScreen) != 0;
	s.Alpha = surface.Alpha;
	s.Masked = surface.Discard;
	return s;
}

// ---- Tracing ----------------------------------------------------------------------------

struct Hit
{
	bool Found;
	float T;
	uint Instance;
	uint Primitive;
	float2 Barycentrics;
	bool FrontFace;
	float3x4 ObjectToWorld;
	float3x4 WorldToObject;
};

Hit TraceRange(float3 origin, float3 direction, float tMin, float tMax)
{
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = direction;
	ray.TMin = tMin;
	ray.TMax = tMax;
	RayQuery<RAY_FLAG_NONE> q;
	q.TraceRayInline(Scene, RAY_FLAG_NONE, RtMaskIntegrator, ray);
	while (q.Proceed())
	{
		if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
			PassesAlpha(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
		{
			q.CommitNonOpaqueTriangleHit();
		}
	}
	Hit hit;
	hit.Found = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
	hit.T = hit.Found ? q.CommittedRayT() : tMax;
	hit.Instance = hit.Found ? q.CommittedInstanceID() : 0u;
	hit.Primitive = hit.Found ? q.CommittedPrimitiveIndex() : 0u;
	hit.Barycentrics = hit.Found ? q.CommittedTriangleBarycentrics() : float2(0.0, 0.0);
	hit.FrontFace = hit.Found ? q.CommittedTriangleFrontFace() : true;
	hit.ObjectToWorld = q.CommittedObjectToWorld3x4();
	hit.WorldToObject = q.CommittedWorldToObject3x4();
	return hit;
}

Hit TraceClosest(float3 origin, float3 direction, float tMax)
{
	return TraceRange(origin, direction, 0.0, tMax);
}

bool Visible(float3 origin, float3 direction, float tMax)
{
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = direction;
	ray.TMin = 0.0;
	ray.TMax = tMax;
	RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> q;
	q.TraceRayInline(Scene, RAY_FLAG_NONE, RtMaskIntegrator, ray);
	while (q.Proceed())
	{
		if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
			PassesAlpha(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
		{
			q.CommitNonOpaqueTriangleHit();
		}
	}
	return q.CommittedStatus() == COMMITTED_NOTHING;
}

float3 Sky(PathTraceView view, float3 direction)
{
	const float3 d = EnvironmentRotateLookup(direction, view.CameraPosition.w);
	return Environment.SampleLevel(LinearSampler, d, 0.0).rgb * (view.Ambient.w * view.SkyIntensity);
}

// ---- BSDF -------------------------------------------------------------------------------

float3 Brdf(HitSurface s, float3 v, float3 l)
{
	return StandardPbrEvaluateBrdf(s.BaseColor, s.Metallic, s.Roughness, s.Normal, v, l); // Includes n.l.
}

float SpecularProbability(HitSurface s, float3 v)
{
	const float3 f0 = lerp(float3(StandardPbrDielectricF0, StandardPbrDielectricF0, StandardPbrDielectricF0), s.BaseColor, s.Metallic);
	const float nDotV = saturate(dot(s.Normal, v));
	const float specular = Luminance(f0 + (1.0 - f0) * pow(1.0 - nDotV, 5.0));
	const float diffuse = Luminance(s.BaseColor) * (1.0 - s.Metallic) * (1.0 - specular);
	// Smooth surfaces send at least half their paths along the reflection: by energy alone a
	// dark polished block reflects in a few percent of frames, and the denoiser averages that away.
	const float smoothFloor = 0.6 * (1.0 - saturate((s.Roughness - 0.15) / 0.45));
	return clamp(max(specular / max(specular + diffuse, 1.0e-4), smoothFloor), 0.05, 0.95);
}

float GgxAlpha(HitSurface s)
{
	const float r = clamp(s.Roughness, StandardPbrMinPerceptualRoughness, 1.0);
	return r * r;
}

// Visible normals of GGX ("Sampling Visible GGX Normals with Spherical Caps", Dupuy and Benyoub 2023).
float3 SampleGgxVndf(float3 vLocal, float alpha, float2 u)
{
	const float3 vh = normalize(float3(alpha * vLocal.xy, vLocal.z));
	const float phi = 2.0 * StandardPbrPi * u.x;
	const float z = (1.0 - u.y) * (1.0 + vh.z) - vh.z;
	const float sinTheta = sqrt(saturate(1.0 - z * z));
	const float3 c = float3(sinTheta * cos(phi), sinTheta * sin(phi), z);
	const float3 h = c + vh;
	return normalize(float3(alpha * h.xy, max(h.z, 1.0e-6)));
}

float GgxPdf(float3 n, float3 v, float3 l, float alpha)
{
	const float3 h = normalize(v + l);
	const float nDotH = saturate(dot(n, h));
	const float nDotV = max(dot(n, v), 1.0e-4);
	const float a2 = alpha * alpha;
	const float d = a2 / (StandardPbrPi * pow(nDotH * nDotH * (a2 - 1.0) + 1.0, 2.0));
	const float g1 = 2.0 * nDotV / (nDotV + sqrt(a2 + (1.0 - a2) * nDotV * nDotV));
	return d * g1 / (4.0 * nDotV);
}

// A direction from the mixture, its BRDF times n.l over the mixture pdf.
bool SampleBsdf(HitSurface s, float3 v, inout Rng rng, out float3 l, out float3 weight)
{
	bool specular;
	return SampleBsdf(s, v, rng, l, weight, specular);
}

bool SampleBsdf(HitSurface s, float3 v, inout Rng rng, out float3 l, out float3 weight, out bool specular)
{
	float3 t;
	float3 b;
	BuildBasis(s.Normal, t, b);
	const float pSpecular = SpecularProbability(s, v);
	const float alpha = GgxAlpha(s);
	const float2 u = rng.Next2();
	specular = rng.Next() < pSpecular;
	if (specular)
	{
		const float3 vLocal = float3(dot(v, t), dot(v, b), dot(v, s.Normal));
		const float3 h = SampleGgxVndf(vLocal, alpha, u);
		const float3 lLocal = reflect(-vLocal, h);
		l = normalize(t * lLocal.x + b * lLocal.y + s.Normal * lLocal.z);
	}
	else
	{
		const float r = sqrt(u.x);
		const float phi = 2.0 * StandardPbrPi * u.y;
		l = normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + s.Normal * sqrt(max(1.0 - u.x, 0.0)));
	}
	const float nDotL = dot(s.Normal, l);
	if (nDotL <= 0.0 || dot(s.GeometricNormal, l) <= 0.0)
	{
		weight = float3(0.0, 0.0, 0.0);
		return false;
	}
	const float pdf = pSpecular * GgxPdf(s.Normal, v, l, alpha) + (1.0 - pSpecular) * nDotL / StandardPbrPi;
	weight = Brdf(s, v, l) / max(pdf, 1.0e-6);
	return true;
}

// ---- Lights -----------------------------------------------------------------------------

// A local-light reservoir: x light row, y weight sum (float), z M, w target pdf of the sample.
struct Reservoir
{
	uint Light;
	float WeightSum;
	float M;
	float TargetPdf;

	[mutating] bool Update(uint light, float weight, float targetPdf, float count, inout Rng rng)
	{
		WeightSum += weight;
		M += count;
		if (weight > 0.0 && rng.Next() * WeightSum <= weight)
		{
			Light = light;
			TargetPdf = targetPdf;
			return true;
		}
		return false;
	}
};

Reservoir EmptyReservoir()
{
	Reservoir r;
	r.Light = 0xFFFFFFFFu;
	r.WeightSum = 0.0;
	r.M = 0.0;
	r.TargetPdf = 0.0;
	return r;
}

// Kept for the next frame: the light (counted from the first local one), its contribution weight
// W = WeightSum / (M p_hat), how many it stands for, and the surface it was picked on.
uint4 PackReservoir(Reservoir r, float distance, float3 normal)
{
	const float w = r.M > 0.0 && r.TargetPdf > 0.0 ? r.WeightSum / (r.M * r.TargetPdf) : 0.0;
	const uint3 n = uint3(round(saturate(normal * 0.5 + 0.5) * float3(2047.0, 2047.0, 1023.0)));
	return uint4(r.Light, asuint(w), f32tof16(min(r.M, 60000.0)) | (f32tof16(min(distance, 60000.0)) << 16), n.x | (n.y << 11) | (n.z << 22));
}

// The local light a proposal picks, and its chance.
uint PickLight(uint count, float u, out float chance)
{
	const uint picks = LightGuide[0];
	const float everywhere = 0.3;
	const uint light = u < everywhere ? min(uint(u / everywhere * float(count)), count - 1u)
									  : LightGuide[4u + min(uint((u - everywhere) / (1.0 - everywhere) * float(picks)), picks - 1u)];
	chance = asfloat(LightGuide[4u + picks + light]);
	return light;
}

float3 LocalLightContribution(HitSurface s, float3 v, uint row, out float3 direction, out float distance)
{
	const GpuLightRecord light = Lights[row];
	const GpuLightSample sample = GpuLightEvaluate(light, s.Position);
	const float3 delta = light.Position - s.Position;
	distance = length(delta);
	direction = sample.Direction;
	if (dot(s.GeometricNormal, direction) <= 0.0)
	{
		return float3(0.0, 0.0, 0.0);
	}
	// A lamp has a size: right beside one (the exhaust's flame at the bumper) light does not grow
	// without end, and a polished surface mirrors a lamp, not a point.
	static const float LampRadius = 0.15;
	HitSurface seen = s;
	const float alpha = GgxAlpha(s);
	seen.Roughness = sqrt(saturate(alpha + LampRadius / (2.0 * max(distance, LampRadius))));
	const float grown = saturate(distance * distance / (4.0 * LampRadius * LampRadius));
	return Brdf(seen, v, direction) * sample.Radiance * grown;
}

float3 DirectLight(PathTraceView view, HitSurface s, float3 v, inout Rng rng, uint2 pixel, bool primary, bool clamp)
{
	const GpuLightHeader header = LightHeader[0];
	float3 sum = float3(0.0, 0.0, 0.0);
	const float3 origin = OffsetRay(s.Position, s.GeometricNormal);

	for (uint i = 0; i < header.DirectionalCount; ++i)
	{
		const GpuLightRecord light = Lights[i];
		float3 t;
		float3 b;
		const float3 axis = -light.Direction;
		BuildBasis(axis, t, b);
		// A uniform point on the sun's disk (small-angle cone).
		const float2 u = rng.Next2();
		const float r = sqrt(u.x) * tan(view.SunAngularRadius);
		const float phi = 2.0 * StandardPbrPi * u.y;
		const float3 l = normalize(axis + t * (r * cos(phi)) + b * (r * sin(phi)));
		if (dot(s.GeometricNormal, l) <= 0.0)
		{
			continue;
		}
		const float3 f = Brdf(s, v, l) * light.Color;
		if (any(f > 0.0) && Visible(origin, l, view.RayDistance))
		{
			sum += f;
		}
	}

	if (header.LocalCount == 0)
	{
		return sum;
	}

	// No more lights than candidates: every one of them, exactly (no selection noise).
	if (header.LocalCount <= view.LightCandidates)
	{
		for (uint row = header.FirstLocalRow; row < header.FirstLocalRow + header.LocalCount; ++row)
		{
			float3 l;
			float d;
			float3 f = LocalLightContribution(s, v, row, l, d);
			if (any(f > 0.0) && Visible(origin, l, max(d - 1.0e-3, 0.0)))
			{
				if (clamp)
				{
					const float lum = Luminance(f);
					f *= lum > view.IndirectClamp ? view.IndirectClamp / lum : 1.0;
				}
				sum += f;
			}
		}
		if (primary && (view.Flags & PathTraceFlagTemporalLights) != 0)
		{
			Reservoirs[pixel.y * view.Width + pixel.x] = PackReservoir(EmptyReservoir(), 0.0, float3(0.0, 1.0, 0.0));
		}
		return sum;
	}

	// Resampled importance sampling over uniformly chosen candidates.
	Reservoir reservoir = EmptyReservoir();
	const uint candidates = max(view.LightCandidates, 1u);
	const uint localCount = min(header.LocalCount, LightGuide[1]);
	if (localCount == 0 || LightGuide[0] == 0)
	{
		return sum;
	}
	for (uint c = 0; c < candidates; ++c)
	{
		float chance;
		const uint row = header.FirstLocalRow + PickLight(localCount, rng.Next(), chance);
		float3 l;
		float d;
		const float target = Luminance(LocalLightContribution(s, v, row, l, d));
		reservoir.Update(row, target / max(chance, 1.0e-6), target, 1.0, rng);
	}

	// Whether this frame's pick is seen from here counts before it joins the earlier ones. Left for
	// after, a lamp behind a wall stayed picked for many frames and its pixels black: specks.
	bool seen = false;
	if (primary && reservoir.WeightSum > 0.0)
	{
		float3 l;
		float d;
		LocalLightContribution(s, v, reservoir.Light, l, d);
		seen = Visible(origin, l, max(d - 1.0e-3, 0.0));
		if (!seen)
		{
			reservoir.WeightSum = 0.0;
			reservoir.TargetPdf = 0.0;
			reservoir.Light = 0xFFFFFFFFu;
		}
	}

	const uint pixelIndex = pixel.y * view.Width + pixel.x;
	// No light stands for more than all of them.
	const float mostWeight = float(localCount) / 0.3;
	if (primary && (view.Flags & PathTraceFlagTemporalLights) != 0)
	{
		const float here = length(s.Position - view.CameraPosition.xyz);
		if ((view.Flags & PathTraceFlagLightHistory) != 0)
		{
			const float2 uv = (float2(pixel) + 0.5) / float2(view.Width, view.Height);
			const float2 previousUv = uv - Velocity[pixel].xy;
			if (all(previousUv >= 0.0) && all(previousUv < 1.0))
			{
				const uint2 previousPixel = min(uint2(previousUv * float2(view.Width, view.Height)), uint2(view.Width - 1, view.Height - 1));
				const uint4 previous = PreviousReservoirs[previousPixel.y * view.Width + previousPixel.x];
				const uint previousCount = LightGuide[2];
				const float previousM = min(f16tof32(previous.z & 0xFFFFu), float(view.MaxLightHistory) * float(candidates));
				const float previousDistance = f16tof32(previous.z >> 16);
				const float3 previousNormal = float3(float(previous.w & 2047u) / 2047.0, float((previous.w >> 11) & 2047u) / 2047.0, float(previous.w >> 22) / 1023.0) * 2.0 - 1.0;
				// Another surface's choice says nothing about this one.
				const bool sameSurface = dot(previousNormal, s.Normal) > 0.85 && abs(previousDistance - here) < 0.06 * here + 0.1 + view.CameraStep;
				const uint moved = previous.x < previousCount ? LightGuide[4u + LightGuide[0] + LightGuide[1] + previous.x] : 0xFFFFFFFFu;
				const float w = min(asfloat(previous.y), mostWeight);
				if (sameSurface && previousM > 0.0 && (previous.x == 0xFFFFFFFFu || w <= 0.0))
				{
					reservoir.M += previousM; // It found none: that counts as well.
				}
				else if (sameSurface && moved < localCount && previousM > 0.0)
				{
					float3 l;
					float d;
					const uint row = header.FirstLocalRow + moved;
					const float target = Luminance(LocalLightContribution(s, v, row, l, d));
					if (reservoir.Update(row, target * w * previousM, target, previousM, rng))
					{
						seen = false; // This one has to be looked for again.
					}
				}
			}
		}
		if (!seen && reservoir.Light != 0xFFFFFFFFu && reservoir.TargetPdf > 0.0)
		{
			float3 l;
			float d;
			LocalLightContribution(s, v, reservoir.Light, l, d);
			seen = Visible(origin, l, max(d - 1.0e-3, 0.0));
			reservoir.WeightSum = seen ? reservoir.WeightSum : 0.0;
		}
		Reservoir kept = reservoir;
		kept.Light = reservoir.Light != 0xFFFFFFFFu ? reservoir.Light - header.FirstLocalRow : 0xFFFFFFFFu;
		Reservoirs[pixelIndex] = PackReservoir(kept, here, s.Normal);
	}

	if (reservoir.Light != 0xFFFFFFFFu && reservoir.TargetPdf > 0.0)
	{
		float3 l;
		float d;
		const float3 f = LocalLightContribution(s, v, reservoir.Light, l, d);
		const float w = min(reservoir.WeightSum / (reservoir.M * reservoir.TargetPdf), mostWeight);
		if (any(f > 0.0) && (seen || (!primary && Visible(origin, l, max(d - 1.0e-3, 0.0)))))
		{
			float3 contribution = f * w;
			if (view.IndirectClamp > 0.0 && (view.Flags & PathTraceFlagReference) == 0)
			{
				const float most = clamp ? view.IndirectClamp : view.IndirectClamp * 4.0;
				const float lum = Luminance(contribution);
				contribution *= lum > most ? most / lum : 1.0;
			}
			sum += contribution;
		}
	}
	return sum;
}

// ---- Main -------------------------------------------------------------------------------

// Relative to the camera. The difference of two world positions far from the origin has too few
// digits left for a direction: the rays would miss their pixels.
float3 Unproject(PathTraceView view, float2 ndc, float depth)
{
	const float4 p = float4(ndc, depth, 1.0);
	const float4 w = float4(dot(view.InverseViewProjection[0], p), dot(view.InverseViewProjection[1], p),
		dot(view.InverseViewProjection[2], p), dot(view.InverseViewProjection[3], p));
	return w.xyz / w.w;
}

// The split-sum environment response (Karis' analytic fit): the specular reflectance a
// denoiser divides out and multiplies back.
float3 SpecularReflectance(HitSurface s, float3 v)
{
	const float3 f0 = lerp(float3(0.04, 0.04, 0.04), s.BaseColor, s.Metallic);
	const float nv = saturate(dot(s.Normal, v));
	const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
	const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
	const float4 r = s.Roughness * c0 + c1;
	const float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
	const float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
	return f0 * ab.x + ab.y;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const PathTraceView view = Views[0];
	const uint2 pixel = id.xy;
	if (pixel.x >= view.Width || pixel.y >= view.Height)
	{
		return;
	}

	// The rasterizer samples pixel centres of the jittered projection: the same point unjittered
	// is the centre minus the jitter.
	const float2 ndc = float2((float(pixel.x) + 0.5) / float(view.Width) * 2.0 - 1.0, 1.0 - (float(pixel.y) + 0.5) / float(view.Height) * 2.0) -
		view.Jitter.xy;
	const float3 camera = view.CameraPosition.xyz;
	const float3 direction = normalize(Unproject(view, ndc, 1.0));
	// The angle one pixel spans: the primary ray's cone.
	const float pixelSpread = length(normalize(Unproject(view, ndc + float2(0.0, 2.0 / float(view.Height)), 1.0)) - direction);
	const float rasterDepth = Depth[pixel];
	const bool reference = (view.Flags & PathTraceFlagReference) != 0;

	// With the raster image kept where the scene has no ray tracing data, the first hit is the
	// rasterized surface: the ray only looks around the raster depth, so silhouettes agree with
	// the raster image, and a surface missing from the scene keeps its raster colour.
	Hit primary;
	bool keep;
	if ((view.Flags & PathTraceFlagKeepRaster) != 0)
	{
		if (rasterDepth <= 0.0)
		{
			primary = (Hit)0;
			keep = true; // Sky in the raster image.
		}
		else
		{
			const float rasterDistance = length(Unproject(view, ndc, rasterDepth));
			const float window = max(0.02 * rasterDistance, 0.05);
			primary = TraceRange(camera, direction, max(rasterDistance - window, 0.0), rasterDistance + window);
			keep = !primary.Found;
		}
	}
	else
	{
		primary = TraceClosest(camera, direction, view.RayDistance);
		keep = !primary.Found;
	}

	if (keep)
	{
		Radiance[pixel] = float4(0.0, 0.0, 0.0, 0.0);
		Surface[pixel] = float4(0.0, 0.0, 0.0, 0.0);
		DiffuseAlbedo[pixel] = float4(0.0, 0.0, 0.0, 0.0);
		SpecularAlbedo[pixel] = float4(0.0, 0.0, 0.0, 0.0);
		NormalRoughness[pixel] = float4(-direction, 1.0);
		// A raster surface kept as it is (beyond the traced scene): its colour is the albedo guide
		// (lighting 1), so the denoiser keeps its texture detail as it would a texture's instead
		// of smoothing it as noise; its own normal guides the edges. The sky has none.
		if (rasterDepth > 0.0)
		{
			const float4 normal = RasterNormal[pixel];
			DiffuseAlbedo[pixel] = float4(saturate(RasterColor[pixel].rgb), 1.0);
			if (dot(normal.xyz, normal.xyz) > 0.25)
			{
				NormalRoughness[pixel] = float4(normalize(normal.xyz), saturate(normal.w));
			}
		}
		SpecularHitDistance[pixel] = 0.0;
		if (view.DebugView == DebugCoverage)
		{
			Radiance[pixel] = float4(0.5, 0.0, 0.0, 1.0);
		}
		if ((view.Flags & PathTraceFlagTemporalLights) != 0)
		{
			Reservoirs[pixel.y * view.Width + pixel.x] = PackReservoir(EmptyReservoir(), 0.0, float3(0.0, 1.0, 0.0));
		}
		return;
	}

	const TriangleFetch first = FetchTriangle(primary.Instance, primary.Primitive, primary.Barycentrics);
	const HitSurface firstSurface =
		ResolveHit(first, primary.ObjectToWorld, primary.WorldToObject, camera, direction, primary.T, primary.FrontFace, -100.0 + view.TextureBias, primary.T * pixelSpread);
	Surface[pixel] = float4(firstSurface.Normal, primary.T);
	DiffuseAlbedo[pixel] = float4(firstSurface.BaseColor * (1.0 - firstSurface.Metallic), 1.0);
	SpecularAlbedo[pixel] = float4(SpecularReflectance(firstSurface, -direction), 1.0);
	NormalRoughness[pixel] = float4(firstSurface.Normal, firstSurface.Roughness);

	if (view.DebugView == DebugAlbedo || view.DebugView == DebugNormal || view.DebugView == DebugCoverage)
	{
		const float3 shown = view.DebugView == DebugAlbedo ? firstSurface.BaseColor
			: view.DebugView == DebugNormal				   ? firstSurface.Normal * 0.5 + 0.5
														   : float3(0.0, 0.5, 0.0);
		Radiance[pixel] = float4(shown, 1.0);
		return;
	}

	if (firstSurface.Screen)
	{
		// A picture, not light: nothing to average (no distance: the history is not used), and
		// nothing for the denoiser to smooth, whose guide it is, lit by 1.
		Radiance[pixel] = float4(firstSurface.Emission, 1.0);
		Surface[pixel] = float4(0.0, 0.0, 0.0, 0.0);
		DiffuseAlbedo[pixel] = float4(saturate(firstSurface.Emission), 1.0);
		SpecularAlbedo[pixel] = float4(0.0, 0.0, 0.0, 0.0);
		NormalRoughness[pixel] = float4(firstSurface.Normal, 1.0);
		SpecularHitDistance[pixel] = 0.0;

		if ((view.Flags & PathTraceFlagTemporalLights) != 0)
		{
			Reservoirs[pixel.y * view.Width + pixel.x] = PackReservoir(EmptyReservoir(), 0.0, float3(0.0, 1.0, 0.0));
		}
		return;
	}

	float3 total = float3(0.0, 0.0, 0.0);
	const uint samples = max(view.SamplesPerPixel, 1u);
	float specularDistance = -1.0;
	for (uint sampleIndex = 0; sampleIndex < samples; ++sampleIndex)
	{
		Rng rng = MakeRng(pixel, view.Frame, sampleIndex);
		HitSurface s = firstSurface;
		float3 v = -direction;
		float3 throughput = float3(1.0, 1.0, 1.0);
		float3 radiance = s.Emission + s.BaseColor * (1.0 - s.Metallic) * view.Ambient.rgb;
		float3 direct = float3(0.0, 0.0, 0.0);
		float3 indirect = float3(0.0, 0.0, 0.0);

		for (uint bounce = 0;; ++bounce)
		{
			const bool clampHere = bounce > 0 && !reference && view.IndirectClamp > 0.0;
			float3 light = DirectLight(view, s, v, rng, pixel, bounce == 0 && sampleIndex == 0, clampHere) * throughput;
			if (clampHere)
			{
				const float lum = Luminance(light);
				light *= lum > view.IndirectClamp ? view.IndirectClamp / lum : 1.0;
			}
			if (bounce == 0)
			{
				direct += light;
			}
			else
			{
				indirect += light;
			}

			if (bounce >= view.MaxBounces)
			{
				break;
			}

			float3 l;
			float3 weight;
			bool specularLobe;
			if (!SampleBsdf(s, v, rng, l, weight, specularLobe))
			{
				break;
			}
			throughput *= weight;

			if (bounce >= 1)
			{
				const float survive = min(max(throughput.x, max(throughput.y, throughput.z)), 0.95);
				if (rng.Next() >= survive)
				{
					break;
				}
				throughput /= survive;
			}

			const float3 origin = OffsetRay(s.Position, s.GeometricNormal);
			const Hit next = TraceClosest(origin, l, view.RayDistance);
			if (bounce == 0 && specularLobe && sampleIndex == 0)
			{
				specularDistance = next.Found ? next.T : view.RayDistance;
			}
			if (!next.Found)
			{
				float3 sky = Sky(view, l) * throughput;
				if (!reference && view.IndirectClamp > 0.0)
				{
					const float lum = Luminance(sky);
					sky *= lum > view.IndirectClamp ? view.IndirectClamp / lum : 1.0;
				}
				indirect += sky;
				break;
			}

			const TriangleFetch f = FetchTriangle(next.Instance, next.Primitive, next.Barycentrics);
			// Bounced rays spread wider than a pixel, as a ray cone would: diffuse ones a lot (a coarse
			// mip), a smooth reflection about as little as the pixel did, so mirrored blocks stay sharp.
			const float bounceSpread = specularLobe ? max(pixelSpread, GgxAlpha(s) * 0.5) : 0.05;
			const float bounceLod = specularLobe ? 2.0 * saturate(GgxAlpha(s) * 4.0) : 2.0;
			s = ResolveHit(f, next.ObjectToWorld, next.WorldToObject, origin, l, next.T, next.FrontFace, bounceLod,
				primary.T * pixelSpread + next.T * bounceSpread);
			v = -l;
			float3 emitted = s.Emission * throughput;
			if (!reference && view.IndirectClamp > 0.0)
			{
				const float lum = Luminance(emitted);
				emitted *= lum > view.IndirectClamp ? view.IndirectClamp / lum : 1.0;
			}
			indirect += emitted;
		}

		total += view.DebugView == DebugDirect ? direct : view.DebugView == DebugIndirect ? indirect : radiance + direct + indirect;
	}

	// One bad number would spread through the denoiser's history and stay there.
	total /= float(samples);
	total = any(isnan(total)) || any(isinf(total)) ? float3(0.0, 0.0, 0.0) : clamp(total, 0.0, 4000.0);
	Radiance[pixel] = float4(total, 1.0);

	// The path took the diffuse lobe first: one ray along a specular sample gives the denoiser the
	// reflection's distance (smooth surfaces only; rough ones blur it out anyway).
	if (specularDistance < 0.0)
	{
		specularDistance = 0.0;
		if (firstSurface.Roughness < 0.6 && view.MaxBounces > 0)
		{
			Rng rng = MakeRng(pixel, view.Frame, 977u);
			float3 t;
			float3 b;
			BuildBasis(firstSurface.Normal, t, b);
			const float3 v = -direction;
			const float3 vLocal = float3(dot(v, t), dot(v, b), dot(v, firstSurface.Normal));
			const float3 h = SampleGgxVndf(vLocal, GgxAlpha(firstSurface), rng.Next2());
			const float3 lLocal = reflect(-vLocal, h);
			const float3 l = lLocal.x * t + lLocal.y * b + lLocal.z * firstSurface.Normal;
			if (dot(l, firstSurface.GeometricNormal) > 0.0)
			{
				const Hit reflection = TraceClosest(OffsetRay(firstSurface.Position, firstSurface.GeometricNormal), l, view.RayDistance);
				specularDistance = reflection.Found ? reflection.T : view.RayDistance;
			}
		}
	}
	SpecularHitDistance[pixel] = min(specularDistance, 60000.0);
}
