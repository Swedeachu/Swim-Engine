// Clustered Forward+ shading (critical-path items 66-67). One source, two programs:
//  - SwimForwardOpaque: opaque and alpha-masked materials; writes linear HDR color
//    (alpha 1) and ObjectId + 1, depth-tested and written;
//  - SwimForwardTransparent (FORWARD_TRANSPARENT=1): StandardPbr::FlagAlphaBlend
//    materials drawn back to front; writes premultiplied color for One /
//    OneMinusSourceAlpha blending, without depth writes.
// Draws come from GPU visibility (the instance id is the draw slot); vertices are
// pulled from the slot's GeometryHeap vertex page as StandardVertex (12 floats).
// Each pixel: StandardPbrResolve -> every directional light + its cluster's local
// lights, each times its shadow factor (Shadows/ShadowRecords.slang) + ambient +
// optional IBL + emission. Mirrors ForwardPlus::Shade; bindings and lighting come from
// ForwardFrame.slang (ForwardPlusDrawBindings).
#include "Resources/DrawIndex.slang"
#include "Features/RainSurface.slang"
#include "Features/WaterSurface.slang"
#include "Features/LandSurface.slang"
#include "Features/PaintSurface.slang"

#ifndef FORWARD_TRANSPARENT
#define FORWARD_TRANSPARENT 0
#endif
// Depth prepass (SwimForwardDepth): the opaque vertex stage and a fragment stage that only
// rejects culled faces and alpha-masked texels, writing depth. The opaque colour pass that
// follows it (SwimForwardOpaquePrepassed, FORWARD_PREPASSED=1) tests that depth (reverse-Z
// GreaterOrEqual, no depth writes) with early fragment tests, so each pixel is shaded once
// instead of once per overlapping surface. It still discards culled faces and masked
// texels exactly like the prepass: those left no depth, so they would pass the test over
// the surface behind them.
#ifndef FORWARD_DEPTH_ONLY
#define FORWARD_DEPTH_ONLY 0
#endif
#ifndef FORWARD_PREPASSED
#define FORWARD_PREPASSED 0
#endif
// SwimForwardBackDepth (FORWARD_DEPTH_ONLY=1, FORWARD_BACK_DEPTH=1): keeps only back faces
// (whatever the material's culling), for the nearest back face per pixel: the far side of
// every visible closed surface (ForwardPlusTargets::BackDepth).
#ifndef FORWARD_BACK_DEPTH
#define FORWARD_BACK_DEPTH 0
#endif
// SwimForwardDepthCoverage (FORWARD_DEPTH_ONLY=1, FORWARD_DEPTH_COVERAGE=1): the depth prepass
// of multisampled frames. Alpha-masked texels write their coverage (ForwardAlphaCoverage) to
// colour target 0's alpha for the pipeline's alpha to coverage, with no colour target bound.
#ifndef FORWARD_DEPTH_COVERAGE
#define FORWARD_DEPTH_COVERAGE 0
#endif
// SwimForwardOpaqueDeferred (FORWARD_PREPASSED=1, FORWARD_DEFERRED_LOCAL=1): the prepassed
// opaque pass without the clustered local lights, writing the surface's base colour and
// metalness to an eighth target; ForwardLocalLights.slang adds the local lights after it.
#ifndef FORWARD_DEFERRED_LOCAL
#define FORWARD_DEFERRED_LOCAL 0
#endif
#include "ForwardPlus/ForwardFrame.slang"

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 WorldPosition : WORLD_POSITION;
	float3 Normal : NORMAL;
	float4 Tangent : TANGENT; // w: bitangent sign, already flipped for mirroring transforms.
	// Centroid: a multisampled edge pixel whose centre lies off the triangle would otherwise read
	// texels past the face's edge in an atlas, and cut-out surfaces there drop to a hole.
	centroid float2 Uv : TEXCOORD0;
	nointerpolation uint Material : MATERIAL;
#if !FORWARD_TRANSPARENT
	// Opaque only: an output the transparent fragment stage never reads would draw a
	// validation warning (Shader-OutputNotConsumed).
	nointerpolation uint ObjectId : OBJECT_ID;
	// Unjittered clip positions of this frame and the previous one (motion vectors).
	float4 CurrentClip : CURRENT_CLIP;
	float4 PreviousClip : PREVIOUS_CLIP;
#endif
	// Bit 0: the transform mirrors (reversed winding). Bit 1: a RenderObjectFlags::Overlay
	// object (no surface fog).
	nointerpolation uint Flags : DRAW_FLAGS;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX, uint drawSlotInput : SWIM_INSTANCE_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const uint drawSlot = DrawInstanceIndex(drawSlotInput);
	const GpuDrawRecord record = DrawRecords[drawSlot];
	const GpuInstanceRecord instance = Instances[record.InstanceRow];
	// Loops copy the transform and vertex once each: GPU-assisted validation instruments
	// every storage-buffer load and flags shaders with more than 75 of them, and Slang
	// otherwise re-loads at each use.
	float4 rows[6];
	for (uint row = 0; row < 6; ++row)
	{
		rows[row] = row < 3 ? Transforms[instance.TransformIndex].Current[row] : Transforms[instance.TransformIndex].Previous[row - 3];
	}
	float4 current[3] = { rows[0], rows[1], rows[2] };
	// This frame's and the previous frame's view-projection rows, copied once each.
	float4 projections[8];
	for (uint row = 0; row < 8; ++row)
	{
		projections[row] = row < 4 ? Views[0].ViewProjection[row] : Views[0].PreviousViewProjection[row - 4];
	}
	float4 viewProjection[4] = { projections[0], projections[1], projections[2], projections[3] };
	const uint base = vertexId * ForwardVertexFloats;
#if FORWARD_TRANSPARENT
	float v[ForwardVertexFloats];
	for (uint i = 0; i < ForwardVertexFloats; ++i)
	{
		v[i] = Vertices[base + i];
	}
#else
	// Three more floats: the previous-frame local position, PreviousVertexOffset
	// vertices further in the same page for GPU-skinned meshes (item 78), or this
	// vertex's own position again (offset 0). Still one load site.
	const uint previousBase = (vertexId + instance.PreviousVertexOffset) * ForwardVertexFloats;
	float v[ForwardVertexFloats + 3];
	for (uint i = 0; i < ForwardVertexFloats + 3; ++i)
	{
		v[i] = Vertices[i < ForwardVertexFloats ? base + i : previousBase + (i - ForwardVertexFloats)];
	}
#endif
	const float3 position = float3(v[0], v[1], v[2]);
	const float3 normal = float3(v[3], v[4], v[5]);
	const float4 tangent = float4(v[6], v[7], v[8], v[9]);
	const float2 uv = float2(v[10], v[11]);

	// precise: the depth prepass (FORWARD_DEPTH_ONLY) and the prepassed shading pass must
	// rasterize bit-identical depths, so no FMA contraction may differ between variants.
	precise const float3 world = GpuSceneTransformPoint(current, position);
	const bool mirrored = ForwardDeterminant(current) < 0.0;
	const float4 p = float4(world, 1.0);
	VertexOutput output;
	precise float4 clip = ForwardProject(viewProjection, p);
	const float4 jitterOverlay = Views[0].JitterOverlay;
	const bool overlay = (instance.Flags & GpuSceneFlagOverlay) != 0u;
	if (overlay)
	{
		clip = ForwardOverlayClip(jitterOverlay.zw, clip);
	}
	// TAA jitter (ForwardPlus::BuildForwardViewRecord): an NDC offset, so clip.xy moves by jitter * w.
	precise const float4 jittered = float4(clip.xy + jitterOverlay.xy * clip.w, clip.zw);
	output.Position = jittered;
	output.WorldPosition = world;
	output.Normal = ForwardTransformNormal(current, normal);
	output.Tangent = float4(ForwardTransformDirection(current, tangent.xyz), (tangent.w < 0.0) != mirrored ? -1.0 : 1.0);
	output.Uv = uv;
	// The table's rows (MaterialCount is its capacity): a length query, not another load.
	uint materialRows;
	uint materialStride;
	Materials.GetDimensions(materialRows, materialStride);
	output.Material = instance.MaterialSet < materialRows ? instance.MaterialSet : 0u;
#if !FORWARD_TRANSPARENT
	output.ObjectId = instance.ObjectId;
	float4 previous[3] = { rows[3], rows[4], rows[5] };
	output.CurrentClip = clip;
	float4 previousViewProjection[4] = { projections[4], projections[5], projections[6], projections[7] };
	const float3 previousPosition = float3(v[ForwardVertexFloats], v[ForwardVertexFloats + 1], v[ForwardVertexFloats + 2]);
	const float4 previousClip = ForwardProject(previousViewProjection, float4(GpuSceneTransformPoint(previous, previousPosition), 1.0));
	output.PreviousClip = overlay ? ForwardOverlayClip(jitterOverlay.zw, previousClip) : previousClip;
#endif
	output.Flags = (mirrored ? 1u : 0u) | (overlay ? 2u : 0u);
	return output;
}

// Alpha to coverage: the share of a pixel's samples an alpha-masked texel covers, from the
// alpha's distance to the cutoff over its change across one pixel (width = fwidth(alpha)).
// The edge is as sharp as a cutoff test but resolves to a smooth line.
float ForwardAlphaCoverage(float alpha, float cutoff, float width)
{
	return saturate((alpha - cutoff) / max(width, 1.0e-4) + 0.5);
}

struct ShadedPixel
{
	float4 Color;	 // Linear radiance, straight alpha.
	float Coverage;	 // ForwardViewFlagAlphaToCoverage: the alpha-masked texel's coverage; 1 otherwise.
	float3 Indirect; // Ambient + IBL (ForwardPlus::IndirectRadiance), already in Color.
	float3 Reflectance; // Split-sum specular reflectance (ForwardPlus::SpecularReflectance).
	float3 Specular;	// Specular IBL (ForwardPlus::SpecularRadiance), part of Indirect.
	float3 Normal;	 // World shading normal.
	float Roughness; // Perceptual.
	float3 BaseColor;
	float Metallic;
	float4 Debug;
	bool UseDebug;
};

// StandardMaterialFlagUnlit: the emission alone (and fog), from the base colour and emissive
// texels only. A blended texel with no coverage is discarded: nothing to blend.
ShadedPixel ShadeUnlitPixel(VertexOutput input, ForwardView view, StandardMaterialParameters material, float2 uvDx, float2 uvDy)
{
	const float4 baseTexel = ForwardMaterialTexel(material, material.BaseColorTexture, input.Uv, uvDx, uvDy);
	const float3 emissiveTexel = material.EmissiveTexture == material.BaseColorTexture
		? baseTexel.rgb
		: ForwardMaterialTexel(material, material.EmissiveTexture, input.Uv, uvDx, uvDy).rgb;
	const float alpha = material.BaseColorFactor.a * baseTexel.a;
	const bool masked = (material.Flags & StandardMaterialFlagAlphaMask) != 0u && alpha < material.AlphaCutoff;
	const bool empty = (material.Flags & StandardMaterialFlagAlphaBlend) != 0u && alpha < 1.0 / 255.0;
	if (masked || empty)
	{
		discard;
	}
	const float4 overlay = material.OverlayColor;
	ForwardLighting lit;
	lit.Radiance = material.EmissiveFactor * lerp(emissiveTexel, overlay.rgb, overlay.a);
	lit.Indirect = float3(0.0, 0.0, 0.0);
	lit.Reflectance = float3(0.0, 0.0, 0.0);
	lit.Specular = float3(0.0, 0.0, 0.0);
	if ((input.Flags & 2u) == 0u)
	{
		ForwardApplySurfaceFog(view, lit, input.WorldPosition);
	}
	ShadedPixel pixel;
	pixel.Specular = lit.Specular;
	pixel.Reflectance = lit.Reflectance;
	pixel.Indirect = lit.Indirect;
	pixel.Color = float4(lit.Radiance, alpha);
	pixel.Coverage = 1.0;
	pixel.Normal = normalize(input.Normal);
	pixel.Roughness = 1.0;
	pixel.BaseColor = float3(0.0, 0.0, 0.0);
	pixel.Metallic = 0.0;
	pixel.UseDebug = false;
	pixel.Debug = float4(0.0, 0.0, 0.0, 1.0);
	return pixel;
}

ShadedPixel ShadePixel(VertexOutput input, bool rasterFrontFacing)
{
	const ForwardView view = Views[0];
	const ClusterGrid grid = Grid[0];
	const StandardMaterialParameters material = ForwardMaterial(input.Material);
	// Derivatives before any discard (uniform control flow): the glint's texture layers.
	const float2 uvDx = ddx(input.Uv);
	const float2 uvDy = ddy(input.Uv);
	const float3 worldDx = ddx(input.WorldPosition);
	const float3 worldDy = ddy(input.WorldPosition);
	// ForwardPlus::BuildFrame: the rasterizer's facing, corrected for mirroring transforms.
	const bool frontFacing = rasterFrontFacing != ((input.Flags & 1u) != 0u);
	// Also after the depth prepass: the prepass wrote no depth where it rejected a culled
	// face or a masked texel, so the surface behind is there and this fragment (nearer)
	// passes the GreaterOrEqual test. Without the discard it would be shaded over that
	// surface, and which one wins depends on the (unordered, GPU-compacted) draw order:
	// alpha-tested foliage flickered between its leaves and its whole card.
	if (ForwardCullsFace(material, frontFacing))
	{
		discard;
	}
	[branch] if ((material.Flags & StandardMaterialFlagUnlit) != 0u)
	{
		return ShadeUnlitPixel(input, view, material, uvDx, uvDy);
	}
	StandardPbrTexels texels;
	texels.BaseColor = ForwardMaterialTexel(material, material.BaseColorTexture, input.Uv, uvDx, uvDy);
	texels.MetallicRoughness = ForwardMaterialTexel(material, material.MetallicRoughnessTexture, input.Uv, uvDx, uvDy).rgb;
	texels.HasNormal = material.NormalTexture != 0;
	texels.TangentNormal = ForwardMaterialTexel(material, material.NormalTexture, input.Uv, uvDx, uvDy).rgb * 2.0 - 1.0;
	texels.Occlusion = ForwardMaterialTexel(material, material.OcclusionTexture, input.Uv, uvDx, uvDy).r;
	texels.Emissive = ForwardMaterialTexel(material, material.EmissiveTexture, input.Uv, uvDx, uvDy).rgb;

	const float3 normal = normalize(input.Normal);
	[branch] if ((material.Flags & StandardMaterialFlagLand) != 0u)
	{
		const LandMix land = LandOn(input.WorldPosition, normal, length(view.CameraPosition - input.WorldPosition));
		float3 color = float3(0.0, 0.0, 0.0);
		for (int plane = 0; plane < 3; ++plane)
		{
			if (land.Planes[plane] <= 0.0)
			{
				continue;
			}
			for (int large = 0; large < 2; ++large)
			{
				color += land.Planes[plane] * (large != 0 ? land.Large : 1.0 - land.Large) *
					Textures[NonUniformResourceIndex(material.BaseColorTexture)].SampleGrad(Samplers[NonUniformResourceIndex(material.MaterialSampler)],
						LandUv(input.WorldPosition, plane, material.AlphaCutoff, large != 0),
						LandUv(input.WorldPosition + worldDx, plane, material.AlphaCutoff, large != 0) - LandUv(input.WorldPosition, plane, material.AlphaCutoff, large != 0),
						LandUv(input.WorldPosition + worldDy, plane, material.AlphaCutoff, large != 0) - LandUv(input.WorldPosition, plane, material.AlphaCutoff, large != 0)).rgb;
			}
		}
		texels.BaseColor.rgb = color * land.Shade;
	}
	const float3 tangent = normalize(input.Tangent.xyz - normal * dot(normal, input.Tangent.xyz) + float3(1.0e-20, 0.0, 0.0));
	const float3 bitangent = cross(normal, tangent) * (input.Tangent.w < 0.0 ? -1.0 : 1.0);
	StandardPbrSurface surface = StandardPbrResolve(material, texels, normal, tangent, bitangent, frontFacing);
	const float alphaWidth = fwidth(surface.Alpha); // Before any discard below.
	float coverage = 1.0;
	if ((material.Flags & StandardMaterialFlagAlphaMask) != 0 && (view.Flags & ForwardViewFlagAlphaToCoverage) != 0)
	{
		coverage = ForwardAlphaCoverage(surface.Alpha, material.AlphaCutoff, alphaWidth);
		surface.Discard = coverage <= 0.0;
	}
	if (surface.Discard)
	{
		discard;
	}
	[branch] if ((material.Flags & StandardMaterialFlagCarPaint) != 0u)
	{
		surface.BaseColor = PaintOnSurface(surface.BaseColor, texels.MetallicRoughness.r, material.EmissiveShade, surface.Normal,
			normalize(view.CameraPosition - input.WorldPosition), input.Uv, max(length(uvDx), length(uvDy)));
	}
	[branch] if ((material.Flags & StandardMaterialFlagWater) != 0u)
	{
		const WaterSurface water = WaterOnSurface(surface.BaseColor, surface.PerceptualRoughness, surface.Normal, tangent, bitangent, input.Uv, view.Rain.z,
			material.NormalScale, material.AlphaCutoff, length(view.CameraPosition - input.WorldPosition));
		surface.BaseColor = water.BaseColor;
		surface.PerceptualRoughness = water.Roughness;
		surface.Normal = water.Normal;
	}
	[branch] if (view.Rain.x > 0.0 && (material.Flags & (StandardMaterialFlagRainWorld | StandardMaterialFlagRainBody)) != 0u)
	{
		const RainWet wet = RainOnSurface(surface.BaseColor, surface.PerceptualRoughness, surface.Normal, surface.Metallic, surface.Occlusion,
			frontFacing ? normal : -normal, input.WorldPosition, input.Uv, (material.Flags & StandardMaterialFlagRainBody) != 0u, view.Rain,
			length(view.CameraPosition - input.WorldPosition));
		surface.BaseColor = wet.BaseColor;
		surface.PerceptualRoughness = wet.Roughness;
		surface.Normal = wet.Normal;
		surface.Occlusion = wet.Occlusion;
	}
	if (material.GlintIntensity > 0.0 && view.Glint.Source.x != GlintModeOff)
	{
		const float3 toCamera = normalize(view.CameraPosition - input.WorldPosition);
		// The material's strength scales the intensity: the texture mode clamps and squares after it.
		GlintParams glintParams = view.Glint;
		glintParams.ColorA.w *= material.GlintIntensity;
		surface.Emissive += GlintEvaluate(glintParams, Textures[NonUniformResourceIndex(view.Glint.Source.y)],
			Samplers[NonUniformResourceIndex(view.Glint.Source.z)], input.Uv, uvDx, uvDy, surface.Normal, toCamera);
	}

	ForwardLighting lit = ForwardLightSurface(view, grid, surface, input.WorldPosition, input.Position.xy);
	// RenderSettings::SurfaceFog, emission included; first-person overlay objects never fog.
	if ((input.Flags & 2u) == 0u)
	{
		ForwardApplySurfaceFog(view, lit, input.WorldPosition);
	}
	ShadedPixel pixel;
	pixel.Specular = lit.Specular;
	pixel.Reflectance = lit.Reflectance;
	pixel.Indirect = lit.Indirect;
	pixel.Color = float4(lit.Radiance, surface.Alpha);
	pixel.Coverage = coverage;
	pixel.Normal = surface.Normal;
	pixel.Roughness = surface.PerceptualRoughness;
	pixel.BaseColor = surface.BaseColor;
	pixel.Metallic = surface.Metallic;
	pixel.UseDebug = view.DebugMode == ForwardDebugClusterHeatmap;
	pixel.Debug = float4(0.0, 0.0, 0.0, 1.0);
	if (pixel.UseDebug)
	{
		const float viewDepth = -dot(grid.ViewRow2, float4(input.WorldPosition, 1.0));
		const ClusterRecord record = ClusterRecords[ClusterIndexFor(grid, input.Position.x, input.Position.y, viewDepth)];
		const float4 heat = ClusterHeatmapColor(record.Count, record.RawCount, grid.Limits.z);
		pixel.Debug = heat.a > 0.0 ? heat : float4(0.0, 0.0, 0.0, 1.0);
	}
	return pixel;
}

#if FORWARD_TRANSPARENT
struct TransparentOutput
{
	float4 Color : SV_Target0;	  // Premultiplied.
	float4 Indirect : SV_Target1; // (0, 0, 0, alpha): the blend scales the opaque indirect radiance by the transmittance.
	float4 Reflectance : SV_Target2; // The same for the specular reflectance and radiance (item 76, SSR).
	float4 Specular : SV_Target3;
};

[shader("fragment")]
TransparentOutput fragmentMain(VertexOutput input, bool frontFacing : SV_IsFrontFace)
{
	const ShadedPixel pixel = ShadePixel(input, frontFacing);
	TransparentOutput output;
	output.Color = float4(pixel.Color.rgb * pixel.Color.a, pixel.Color.a);
	output.Indirect = float4(0.0, 0.0, 0.0, pixel.Color.a);
	output.Reflectance = output.Indirect;
	output.Specular = output.Indirect;
	return output;
}
#else
struct OpaqueOutput
{
	float4 Color : SV_Target0;
	float ObjectId : SV_Target1;
	float2 Velocity : SV_Target2; // ForwardPlus::MotionVector: UV of this frame minus UV of the previous.
	float4 Normal : SV_Target3;	  // World shading normal, perceptual roughness (item 76).
	float4 Indirect : SV_Target4; // Ambient + IBL radiance, 0 in debug views (item 76).
	float4 Reflectance : SV_Target5; // Split-sum specular reflectance, 0 in debug views (item 76, SSR).
	float4 Specular : SV_Target6;	 // Specular IBL radiance (part of Indirect), 0 in debug views.
#if FORWARD_DEFERRED_LOCAL
	float4 Material : SV_Target7; // Base colour, metalness; alpha -1 in debug views (no local lights added).
#endif
};

#if FORWARD_DEPTH_ONLY
// Depth prepass: coverage only.
[shader("fragment")]
#if FORWARD_DEPTH_COVERAGE
float4 fragmentMain(VertexOutput input, bool rasterFrontFacing : SV_IsFrontFace) : SV_Target0
#else
void fragmentMain(VertexOutput input, bool rasterFrontFacing : SV_IsFrontFace)
#endif
{
#if FORWARD_DEPTH_COVERAGE
	float coverage = 1.0;
#endif
	const StandardMaterialParameters material = ForwardMaterial(input.Material);
	const float2 uvDx = ddx(input.Uv); // Before any discard.
	const float2 uvDy = ddy(input.Uv);
	const bool frontFacing = rasterFrontFacing != ((input.Flags & 1u) != 0u);
#if FORWARD_BACK_DEPTH
	if (frontFacing)
	{
		discard;
	}
#else
	if (ForwardCullsFace(material, frontFacing))
	{
		discard;
	}
#endif
	if ((material.Flags & StandardMaterialFlagAlphaMask) != 0)
	{
		const float alpha = material.BaseColorFactor.a * ForwardMaterialTexel(material, material.BaseColorTexture, input.Uv, uvDx, uvDy).a;
#if FORWARD_DEPTH_COVERAGE
		coverage = ForwardAlphaCoverage(alpha, material.AlphaCutoff, fwidth(alpha));
		if (coverage <= 0.0)
#else
		if (alpha < material.AlphaCutoff)
#endif
		{
			discard;
		}
	}
#if FORWARD_DEPTH_COVERAGE
	return float4(0.0, 0.0, 0.0, coverage);
#endif
}
#else
#if FORWARD_PREPASSED
[earlydepthstencil]
#endif
[shader("fragment")]
OpaqueOutput fragmentMain(VertexOutput input, bool frontFacing : SV_IsFrontFace)
{
	const ShadedPixel pixel = ShadePixel(input, frontFacing);
	OpaqueOutput output;
	// Alpha is the coverage of alpha-to-coverage draws (1 for every other surface).
	output.Color = pixel.UseDebug ? pixel.Debug : float4(pixel.Color.rgb, pixel.Coverage);
	output.ObjectId = float(input.ObjectId + 1u);
	const float2 now = input.CurrentClip.xy / input.CurrentClip.w;
	const float2 before = input.PreviousClip.xy / input.PreviousClip.w;
	output.Velocity = (now - before) * float2(0.5, -0.5);
	output.Normal = float4(pixel.Normal, pixel.Roughness);
	output.Indirect = float4(pixel.UseDebug ? float3(0.0, 0.0, 0.0) : pixel.Indirect, 1.0);
	output.Reflectance = float4(pixel.UseDebug ? float3(0.0, 0.0, 0.0) : pixel.Reflectance, 1.0);
	output.Specular = float4(pixel.UseDebug ? float3(0.0, 0.0, 0.0) : pixel.Specular, 1.0);
#if FORWARD_DEFERRED_LOCAL
	output.Material = float4(pixel.BaseColor, pixel.UseDebug ? -1.0 : pixel.Metallic);
#endif
	return output;
}
#endif // FORWARD_DEPTH_ONLY
#endif
