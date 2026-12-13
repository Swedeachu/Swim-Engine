// Standard metallic-roughness shading (critical-path item 60). Mirrors
// Engine/Systems/Renderer/Materials/StandardPbr.cpp line for line: Lambert diffuse,
// GGX distribution, height-correlated Smith visibility, Schlick Fresnel with
// F0 = 0.04 for dielectrics. Colors are linear; sRGB textures are decoded by the
// sampler (RGBA8UnormSrgb views). Texture index 0 is the bindless fallback (white),
// and a zero NormalTexture means "no normal map". Shaders sample the textures from
// their own bindless arrays (see RhiSmoke/StandardMaterialDraw.slang) and pass the
// texels in. Image-based lighting (item 61) enters through StandardPbrEnvironment,
// looked up by Environment/EnvironmentLighting.slang.
#ifndef SWIM_STANDARD_PBR_SLANG
#define SWIM_STANDARD_PBR_SLANG
#include "Materials/StandardMaterialParameters.slang"

static const float StandardPbrPi = 3.14159265358979323846;
static const float StandardPbrMinPerceptualRoughness = 0.045;
static const float StandardPbrDielectricF0 = 0.04;

float StandardPbrDistributionGgx(float nDotH, float alpha)
{
	const float a2 = alpha * alpha;
	const float f = (nDotH * a2 - nDotH) * nDotH + 1.0;
	return a2 / (StandardPbrPi * f * f);
}

float StandardPbrVisibilitySmithGgxCorrelated(float nDotV, float nDotL, float alpha)
{
	const float a2 = alpha * alpha;
	const float ggxV = nDotL * sqrt(nDotV * nDotV * (1.0 - a2) + a2);
	const float ggxL = nDotV * sqrt(nDotL * nDotL * (1.0 - a2) + a2);
	return 0.5 / (ggxV + ggxL);
}

float3 StandardPbrFresnelSchlick(float3 f0, float vDotH)
{
	const float f = pow(1.0 - vDotH, 5.0);
	return f0 + (1.0 - f0) * f;
}

// BRDF times N.L for unit vectors pointing away from the surface. grazing scales Fresnel's rise
// toward 1 at grazing angles (0 for thin cards: they keep F0).
float3 StandardPbrEvaluateBrdf(float3 baseColor, float metallicInput, float perceptualRoughness, float3 normal, float3 view, float3 light,
	float grazing = 1.0)
{
	const float nDotL = dot(normal, light);
	if (nDotL <= 0.0)
	{
		return float3(0.0, 0.0, 0.0);
	}
	const float nDotV = max(dot(normal, view), 1.0e-4);
	const float3 halfVector = normalize(view + light);
	const float nDotH = clamp(dot(normal, halfVector), 0.0, 1.0);
	const float vDotH = clamp(dot(view, halfVector), 0.0, 1.0);
	const float roughness = clamp(perceptualRoughness, StandardPbrMinPerceptualRoughness, 1.0);
	const float alpha = roughness * roughness;
	const float metallic = clamp(metallicInput, 0.0, 1.0);
	const float3 f0 = StandardPbrDielectricF0 + (baseColor - StandardPbrDielectricF0) * metallic;
	const float3 diffuseColor = baseColor * (1.0 - metallic);
	const float3 fresnel = f0 + (1.0 - f0) * (pow(1.0 - vDotH, 5.0) * grazing);
	const float dv = StandardPbrDistributionGgx(nDotH, alpha) * StandardPbrVisibilitySmithGgxCorrelated(nDotV, nDotL, alpha);
	const float3 diffuse = (1.0 - fresnel) * diffuseColor / StandardPbrPi;
	return (diffuse + dv * fresnel) * nDotL;
}

struct StandardPbrTexels
{
	float4 BaseColor;
	float3 MetallicRoughness;
	float3 TangentNormal; // In [-1, 1]; ignored unless HasNormal.
	bool HasNormal;
	float Occlusion;
	float3 Emissive;
};

struct StandardPbrLighting
{
	float3 View;
	float3 LightDirection;
	float3 LightRadiance;
	float3 Ambient;
};

// Linear color and alpha; Discard is set when alpha masking rejects the pixel.
struct StandardPbrResult
{
	float4 Color;
	bool Discard;
};

// A pixel's material inputs after texturing, normal mapping and the alpha test
// (StandardPbr::ResolvedSurface).
struct StandardPbrSurface
{
	float3 Normal;
	float3 BaseColor;
	float Metallic;
	float PerceptualRoughness;
	float Occlusion;
	float3 Emissive;
	float Alpha;
	bool Discard; // Alpha masking rejected the pixel.
	bool Thin;	  // An alpha-tested two-sided card (StandardPbrStabilizeThin).
};

bool StandardPbrIsThin(StandardMaterialParameters parameters)
{
	const uint thin = StandardMaterialFlagAlphaMask | StandardMaterialFlagDoubleSided;
	return (parameters.Flags & thin) == thin;
}

// Alpha-tested two-sided cards (leaves, stems, grass) turn edge-on and away from the viewer,
// where GGX and Fresnel run to white flecks. Their roughness is floored when resolved, their
// normal bent to face the viewer a little when lit, and their Fresnel held at F0 (no grazing
// rise), so the specular stays dim and stable. Surfaces built by hand set Thin themselves.
static const float StandardPbrThinMinPerceptualRoughness = 0.6;
static const float StandardPbrThinMinFacing = 0.2;

void StandardPbrStabilizeThin(inout StandardPbrSurface surface, float3 view)
{
	const float facing = dot(surface.Normal, view);
	if (surface.Thin && facing < StandardPbrThinMinFacing)
	{
		surface.Normal = normalize(surface.Normal + view * (StandardPbrThinMinFacing - facing));
	}
}

StandardPbrSurface StandardPbrResolve(StandardMaterialParameters parameters, StandardPbrTexels texels, float3 geometricNormal,
	float3 tangent, float3 bitangent, bool frontFacing)
{
	StandardPbrSurface surface;
	const float alpha = parameters.BaseColorFactor.a * texels.BaseColor.a;
	surface.Discard = (parameters.Flags & StandardMaterialFlagAlphaMask) != 0 && alpha < parameters.AlphaCutoff;
	const bool flip = !frontFacing && (parameters.Flags & StandardMaterialFlagDoubleSided) != 0;
	float3 normal = flip ? -geometricNormal : geometricNormal;
	if (texels.HasNormal)
	{
		const float3 n = normalize(float3(texels.TangentNormal.xy * parameters.NormalScale, texels.TangentNormal.z));
		normal = normalize(tangent * n.x + bitangent * n.y + normal * n.z);
	}
	surface.Normal = normal;
	const float4 overlay = parameters.OverlayColor;
	surface.BaseColor = parameters.BaseColorFactor.rgb * lerp(texels.BaseColor.rgb, overlay.rgb, overlay.a);
	surface.Emissive = parameters.EmissiveFactor * lerp(texels.Emissive, overlay.rgb, overlay.a);
	if ((parameters.Flags & StandardMaterialFlagEmissiveShade) != 0)
	{
		const float4 shade = parameters.EmissiveShade;
		const float lit = shade.x + (1.0 - shade.x) * (1.0 + normal.y) * 0.5 + shade.y * normal.x * normal.x + shade.z * normal.z * normal.z;
		surface.Emissive *= pow(max(lit, 0.0), shade.w);
	}
	surface.Metallic = parameters.MetallicFactor * texels.MetallicRoughness.b;
	surface.PerceptualRoughness = parameters.RoughnessFactor * texels.MetallicRoughness.g;
	surface.Occlusion = 1.0 + parameters.OcclusionStrength * (texels.Occlusion - 1.0);
	surface.Alpha = alpha;
	surface.Thin = StandardPbrIsThin(parameters);
	if (surface.Thin)
	{
		surface.PerceptualRoughness = max(surface.PerceptualRoughness, StandardPbrThinMinPerceptualRoughness);
	}
	return surface;
}

// Specular anti-aliasing (Tokuyoshi and Kaplanyan): widens the GGX lobe by the screen-space
// variance of the shading normal (its ddx / ddy), so normal detail smaller than a pixel
// (distant foliage, thin edges) blurs into roughness instead of sparkling.
static const float StandardPbrSpecularAaVariance = 0.25;
static const float StandardPbrSpecularAaMaxKernel = 0.18;

float StandardPbrSpecularAntiAlias(float perceptualRoughness, float3 normalDdx, float3 normalDdy)
{
	const float roughness = clamp(perceptualRoughness, StandardPbrMinPerceptualRoughness, 1.0);
	const float alpha = roughness * roughness;
	const float variance = StandardPbrSpecularAaVariance * (dot(normalDdx, normalDdx) + dot(normalDdy, normalDdy));
	const float alpha2 = saturate(alpha * alpha + min(2.0 * variance, StandardPbrSpecularAaMaxKernel));
	return sqrt(sqrt(alpha2));
}

// Image-based lighting inputs (StandardPbr::EnvironmentTerms): irradiance / pi at the
// normal, prefiltered radiance at the reflection vector and the split-sum LUT (A, B).
struct StandardPbrEnvironment
{
	float3 Irradiance;
	float3 Prefiltered;
	float BrdfScale;
	float BrdfBias;
};

float3 StandardPbrEvaluateEnvironment(StandardPbrSurface surface, float3 view, StandardPbrEnvironment environment)
{
	const float roughness = clamp(surface.PerceptualRoughness, StandardPbrMinPerceptualRoughness, 1.0);
	const float metallic = clamp(surface.Metallic, 0.0, 1.0);
	const float nDotV = clamp(dot(surface.Normal, view), 1.0e-4, 1.0);
	// Thin cards keep F0: edge-on leaves and stems would otherwise mirror the sky in white flecks.
	const float fresnel = surface.Thin ? 0.0 : pow(1.0 - nDotV, 5.0);
	const float3 f0 = StandardPbrDielectricF0 + (surface.BaseColor - StandardPbrDielectricF0) * metallic;
	const float3 diffuseColor = surface.BaseColor * (1.0 - metallic);
	const float3 fr = max(float3(1.0 - roughness), f0) - f0;
	const float3 ks = f0 + fr * fresnel;
	const float3 singleScatter = ks * environment.BrdfScale + environment.BrdfBias;
	const float3 specular = environment.Prefiltered * singleScatter;
	const float3 diffuse = environment.Irradiance * diffuseColor * (1.0 - singleScatter);
	return (diffuse + specular) * surface.Occlusion;
}

// StandardPbr::EnvironmentSpecularWeight (item 76): (kS * A + B) * occlusion.
float3 StandardPbrEnvironmentSpecularWeight(StandardPbrSurface surface, float3 view, float brdfScale, float brdfBias)
{
	const float roughness = clamp(surface.PerceptualRoughness, StandardPbrMinPerceptualRoughness, 1.0);
	const float metallic = clamp(surface.Metallic, 0.0, 1.0);
	const float nDotV = clamp(dot(surface.Normal, view), 1.0e-4, 1.0);
	// Thin cards keep F0: edge-on leaves and stems would otherwise mirror the sky in white flecks.
	const float fresnel = surface.Thin ? 0.0 : pow(1.0 - nDotV, 5.0);
	const float3 f0 = StandardPbrDielectricF0 + (surface.BaseColor - StandardPbrDielectricF0) * metallic;
	const float3 fr = max(float3(1.0 - roughness), f0) - f0;
	const float3 ks = f0 + fr * fresnel;
	return (ks * brdfScale + brdfBias) * surface.Occlusion;
}

// Direct light + constant ambient + optional IBL + emission (StandardPbr::ShadeResolved).
float4 StandardPbrShadeResolved(StandardPbrSurface surface, StandardPbrLighting lighting, bool hasEnvironment,
	StandardPbrEnvironment environment)
{
	const float3 brdf = StandardPbrEvaluateBrdf(
		surface.BaseColor, surface.Metallic, surface.PerceptualRoughness, surface.Normal, lighting.View, lighting.LightDirection);
	const float3 ibl = hasEnvironment ? StandardPbrEvaluateEnvironment(surface, lighting.View, environment) : float3(0.0, 0.0, 0.0);
	const float3 color = brdf * lighting.LightRadiance + lighting.Ambient * surface.BaseColor * surface.Occlusion + ibl + surface.Emissive;
	return float4(color, surface.Alpha);
}

StandardPbrResult StandardPbrShade(StandardMaterialParameters parameters, StandardPbrTexels texels, float3 geometricNormal, float3 tangent,
	float3 bitangent, bool frontFacing, StandardPbrLighting lighting)
{
	const StandardPbrSurface surface = StandardPbrResolve(parameters, texels, geometricNormal, tangent, bitangent, frontFacing);
	StandardPbrEnvironment none;
	none.Irradiance = float3(0.0, 0.0, 0.0);
	none.Prefiltered = float3(0.0, 0.0, 0.0);
	none.BrdfScale = 0.0;
	none.BrdfBias = 0.0;
	StandardPbrResult result;
	result.Discard = surface.Discard;
	result.Color = StandardPbrShadeResolved(surface, lighting, false, none);
	return result;
}

#endif
