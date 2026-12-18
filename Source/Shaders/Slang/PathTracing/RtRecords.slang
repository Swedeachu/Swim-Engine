// Ray tracing scene records (Engine/Systems/Renderer/PathTracing/RtRecords.h mirrors them).
#ifndef SWIM_RT_RECORDS_SLANG
#define SWIM_RT_RECORDS_SLANG

// One vertex of the ray tracing geometry pool (32 bytes). Normal and Tangent are octahedral
// snorm16x2; with RtInstanceFlagVoxel, Tangent holds a linear RGBA8 tint instead (faces are
// axis-aligned, so the tangent follows from the normal). Material: bits 0-23 a palette entry
// (voxel geometry) or 0xFFFFFF for the instance material; bit 31 the tangent sign.
struct RtVertex
{
	float3 Position;
	uint Normal;
	float2 Uv;
	uint Tangent;
	uint Material;
};

static const uint RtVertexInstanceMaterial = 0xFFFFFFu;
static const uint RtVertexTangentSign = 1u << 31;

static const uint RtInstanceFlagVoxel = 1u << 0;	   // Palette materials sampled from the voxel texture array.
static const uint RtInstanceFlagDoubleSided = 1u << 1; // Back faces are shaded with the flipped normal.
static const uint RtInstanceFlagAlphaTest = 1u << 2;   // Non-opaque: the candidate loop tests alpha.
static const uint RtInstanceFlagEmissive = 1u << 3;

// One TLAS instance's record (32 bytes), indexed by CommittedInstanceID().
struct RtInstanceRecord
{
	uint VertexBase; // First RtVertex of the geometry; indices are relative to it.
	uint IndexBase;	 // First index of the geometry in the index pool.
	uint Material;	 // GpuMaterialTable row, or the palette base with RtInstanceFlagVoxel.
	uint Flags;
	uint ObjectId;
	uint Reserved0;
	uint Reserved1;
	uint Reserved2;
};

// A voxel palette entry (16 bytes): which layer of the voxel texture array, and scalars.
struct RtPaletteEntry
{
	uint Layer;		// Bits 0-15 texture array layer; bit 16 alpha-tested; bit 17 the tint applies.
	float Roughness;
	float Metallic;
	float Emission; // Emitted radiance scale on the base colour (0: none).
};

// RtMask::Distant: primary-visibility passes only; the integrator's rays leave it out.
static const uint RtMaskDistant = 0x08u;
static const uint RtMaskIntegrator = 0xFFu & ~RtMaskDistant;

static const uint RtPaletteAlphaTest = 1u << 16;
static const uint RtPaletteTinted = 1u << 17;
static const uint RtPaletteNoSurfaceMaps = 1u << 18;

float2 RtOctWrap(float2 v)
{
	return (1.0 - abs(v.yx)) * select(v >= 0.0, float2(1.0, 1.0), float2(-1.0, -1.0));
}

uint RtPackOct(float3 n)
{
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	float2 e = n.z >= 0.0 ? n.xy : RtOctWrap(n.xy);
	const int2 q = int2(round(clamp(e, -1.0, 1.0) * 32767.0));
	return (uint(q.x) & 0xFFFFu) | (uint(q.y) << 16);
}

float3 RtUnpackOct(uint packed)
{
	const int2 q = int2(int(packed << 16) >> 16, int(packed) >> 16);
	const float2 e = float2(q) / 32767.0;
	float3 n = float3(e, 1.0 - abs(e.x) - abs(e.y));
	const float t = saturate(-n.z);
	n.xy += select(n.xy >= 0.0, float2(-t, -t), float2(t, t));
	return normalize(n);
}

#endif
