// Parameter record of the standard metallic-roughness material (critical-path item
// 58). The C++ MaterialTemplate layout is derived from this struct's reflection
// (Tools/ShaderCompiler/ShaderMaterialLayout.h); uint fields ending in "Texture"
// or "Sampler" are bindless indices (BindlessResourceTable, 0 = fallback).
#ifndef SWIM_STANDARD_MATERIAL_PARAMETERS_SLANG
#define SWIM_STANDARD_MATERIAL_PARAMETERS_SLANG

static const uint StandardMaterialFlagAlphaMask = 1u << 0;
static const uint StandardMaterialFlagDoubleSided = 1u << 1;
static const uint StandardMaterialFlagAlphaBlend = 1u << 2; // Drawn by the sorted transparent Forward+ pass.
// Pixel art (PixelArtSampling.slang): MaterialSampler packs the point sampler (low 16 bits) and
// the minification sampler (high 16 bits). Read sampler indices through the helpers below.
static const uint StandardMaterialFlagPixelArt = 1u << 3;
// With StandardMaterialFlagPixelArt: smooth minification (PixelArtSampleSmooth) instead of nearest texels.
static const uint StandardMaterialFlagPixelArtSmooth = 1u << 4;
// The emission takes a fixed directional shade (StandardMaterialParameters::EmissiveShade).
static const uint StandardMaterialFlagEmissiveShade = 1u << 5;
// Emission alone (and fog): no lights, shadows or environment.
static const uint StandardMaterialFlagUnlit = 1u << 6;
// Rain on the surface (Features/RainSurface.slang): in world space, or fixed to the surface.
static const uint StandardMaterialFlagRainWorld = 1u << 7;
static const uint StandardMaterialFlagRainBody = 1u << 8;
// Moving water (Features/WaterSurface.slang): NormalScale is how choppy, AlphaCutoff the current in m/s.
static const uint StandardMaterialFlagWater = 1u << 9;
// Land (Features/LandSurface.slang): the colour from world space; AlphaCutoff is the metres of one tile.
static const uint StandardMaterialFlagLand = 1u << 10;
// Car paint (Features/PaintSurface.slang): EmissiveShade is the colour at the edges and the flake.
static const uint StandardMaterialFlagCarPaint = 1u << 11;
// A screen showing a live view: with Unlit, the path tracer shows its picture as it is, this
// frame's, instead of averaging it over time as it does light.
static const uint StandardMaterialFlagScreen = 1u << 12;

struct StandardMaterialParameters
{
	float4 BaseColorFactor;
	float3 EmissiveFactor;
	float MetallicFactor;
	float RoughnessFactor;
	float NormalScale;
	float OcclusionStrength;
	float AlphaCutoff;
	uint BaseColorTexture;
	uint MetallicRoughnessTexture;
	uint NormalTexture;
	uint OcclusionTexture;
	uint EmissiveTexture;
	uint MaterialSampler;
	uint Flags;
	float GlintIntensity; // > 0: the view's glint (ForwardView::Glint) is added to the emission, scaled by it.
	// The base colour and emissive texels mixed toward rgb by a, before the factors apply.
	float4 OverlayColor;
	// With StandardMaterialFlagEmissiveShade: the emission times (x + (1 - x)(1 + n.y) / 2 + y n.x^2 +
	// z n.z^2) to the power w, n the world normal (a fixed light from above with side terms; w turns
	// a display-referred shade linear).
	float4 EmissiveShade;
};

// The same 112-byte record as seven rows. Programs near the GPU-assisted validation budget
// bind StructuredBuffer<StandardMaterialRows> and copy a record in one loop: one
// instrumented load instead of one per field.
struct StandardMaterialRows
{
	float4 Rows[7];
};

StandardMaterialParameters StandardMaterialFromRows(float4 rows[7])
{
	StandardMaterialParameters material;
	material.BaseColorFactor = rows[0];
	material.EmissiveFactor = rows[1].xyz;
	material.MetallicFactor = rows[1].w;
	material.RoughnessFactor = rows[2].x;
	material.NormalScale = rows[2].y;
	material.OcclusionStrength = rows[2].z;
	material.AlphaCutoff = rows[2].w;
	material.BaseColorTexture = asuint(rows[3].x);
	material.MetallicRoughnessTexture = asuint(rows[3].y);
	material.NormalTexture = asuint(rows[3].z);
	material.OcclusionTexture = asuint(rows[3].w);
	material.EmissiveTexture = asuint(rows[4].x);
	material.MaterialSampler = asuint(rows[4].y);
	material.Flags = asuint(rows[4].z);
	material.GlintIntensity = rows[4].w;
	material.OverlayColor = rows[5];
	material.EmissiveShade = rows[6];
	return material;
}

// The sampler for ordinary (implicit-derivative) sampling: the point one of a pixel-art pair.
uint StandardMaterialSamplerIndex(StandardMaterialParameters material)
{
	return (material.Flags & StandardMaterialFlagPixelArt) != 0 ? (material.MaterialSampler & 0xFFFFu) : material.MaterialSampler;
}

// The minification sampler of a pixel-art pair, otherwise the material sampler.
uint StandardMaterialMinifiedSamplerIndex(StandardMaterialParameters material)
{
	return (material.Flags & StandardMaterialFlagPixelArt) != 0 ? (material.MaterialSampler >> 16) : material.MaterialSampler;
}

#endif
