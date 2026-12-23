// Runtime sky background (Phase 23). Runs before the Clustered Forward+ opaque pass,
// which then loads its colour and depth and clears every other target
// (ForwardPlusTargets::ClearAuxiliary): this pass clears depth (reverse-Z far = 0) and
// fills the color target with the procedural sky seen through each pixel, so transparent surfaces blend
// over the sky and screen-space effects see an empty background. The sky mirrors
// Environment::ProceduralSky::Evaluate (EnvironmentSky.slang), rotated and scaled like
// the image-based lighting the frame uses.
//
// SkyCubemap (SKY_CUBEMAP=1, FrameRenderer::SetSkyCubemap) draws the same background from a
// cube map instead: the view ray, rotated like the environment, looks the cube up with z
// mirrored (the faces are a left-handed cube whose +Z is the camera's default forward,
// world -Z), scaled by RenderSettings::SkyCubemapIntensity (RayRight.w).
#include "Resources/DrawIndex.slang"
#include "Environment/EnvironmentCommon.slang"

#ifndef SKY_CUBEMAP
#define SKY_CUBEMAP 0
#endif

#if SKY_CUBEMAP
[[vk::binding(0, 0)]] TextureCube<float4> SkyCube; // sRGB view: linear on read.
[[vk::binding(1, 0)]] SamplerState SkySampler;
#endif

// 128 bytes (the guaranteed push-constant budget). The view ray of an NDC point is
// Forward + x * Right + y * Up, with Right/Up scaled by the tangents of the half fields
// of view (the camera's unjittered frustum; the far plane is at infinity).
struct SkyBackgroundConstants
{
	float4 RayRight;	 // w: sky intensity x environment intensity.
	float4 RayUp;		 // w: environment rotation (radians).
	float4 RayForward;	 // w: sun sharpness.
	float4 Zenith;		 // w: RenderSettings::SkyClouds Cover.
	float4 Horizon;		 // w: its Drift.
	float4 Ground;		 // w: ProceduralSky::GroundFalloff.
	float4 SunDirection; // Normalized, toward the sun; w: its Seed.
	float4 SunColor;	 // w: unused.
};

[[vk::push_constant]] ConstantBuffer<SkyBackgroundConstants> Constants;

struct VertexOutput
{
	float4 Position : SV_Position;
	float2 Ndc : TEXCOORD0;
};

struct FragmentOutput
{
	float4 Color : SV_Target0;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	static const float2 positions[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };
	VertexOutput output;
	output.Position = float4(positions[vertexId], 0.0, 1.0);
	output.Ndc = positions[vertexId];
	return output;
}

float3 EvaluateSky(float3 direction)
{
	const float3 d = normalize(direction);
	const float up = clamp(d.y, -1.0, 1.0);
	const float falloff = up >= 0.0 ? 2.0 : max(Constants.Ground.w, 1.0);
	const float blend = 1.0 - pow(1.0 - abs(up), falloff);
	const float3 end = up >= 0.0 ? Constants.Zenith.rgb : Constants.Ground.rgb;
	const float lobe = pow(max(dot(d, Constants.SunDirection.xyz), 0.0), Constants.RayForward.w);
	return (Constants.Horizon.rgb + (end - Constants.Horizon.rgb) * blend + Constants.SunColor.rgb * lobe) * Constants.RayRight.w;
}

// Whole numbers, so that a corner is the same from all four cells round it.
float CloudHash(int2 cell)
{
	uint h = uint(cell.x) * 374761393u + uint(cell.y) * 668265263u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return float((h ^ (h >> 16)) & 0xffffu) / 65535.0;
}

float CloudNoise(float2 p)
{
	const float2 base = floor(p);
	const int2 cell = int2(base);
	const float2 f = p - base;
	const float2 w = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(CloudHash(cell), CloudHash(cell + int2(1, 0)), w.x), lerp(CloudHash(cell + int2(0, 1)), CloudHash(cell + int2(1, 1)), w.x), w.y);
}

float CloudDensity(float2 p, float cover, uint octaves)
{
	float sum = 0.0;
	float weight = 0.5;
	float total = 0.0;

	for (uint k = 0; k < octaves; ++k)
	{
		sum += weight * CloudNoise(p);
		total += weight;
		weight *= 0.5;
		p = float2(p.x * 1.6 - p.y * 1.2, p.x * 1.2 + p.y * 1.6) + 7.3;
	}

	return saturate((sum / total - lerp(0.78, 0.18, cover)) / 0.3);
}

// A layer of cumulus over the flat earth, lit from the sun's side, thinning into the haze at
// the horizon.
float3 AddClouds(float3 sky, float3 d)
{
	const float cover = Constants.Zenith.w;

	if (cover <= 0.0 || d.y <= 0.015)
	{
		return sky;
	}

	const float2 at = d.xz / (d.y + 0.09) * 1.15 + float2(Constants.Horizon.w * 0.006, Constants.Horizon.w * 0.002) + Constants.SunDirection.w;
	const float density = CloudDensity(at, cover, 5);

	if (density <= 0.0)
	{
		return sky;
	}

	// Darker where there is more cloud between here and the sun.
	const float2 toSun = normalize(Constants.SunDirection.xz + float2(1e-4, 0.0));
	const float between = CloudDensity(at + toSun * 0.16, cover, 3);
	const float glow = pow(max(dot(d, Constants.SunDirection.xyz), 0.0), 6.0);
	const float3 sun = Constants.SunColor.rgb * 0.085;
	const float3 base = lerp(Constants.Horizon.rgb, Constants.Zenith.rgb, 0.35);
	const float grey = dot(base, float3(0.3, 0.5, 0.2));
	const float3 shade = lerp(base, grey.xxx, 0.4) * lerp(0.85, 0.6, cover);
	const float light = saturate(1.0 - 0.8 * between) * (1.0 - 0.75 * cover * cover);
	const float3 cloud = (shade + sun * light * (0.75 + 1.4 * glow)) * Constants.RayRight.w;
	const float opacity = smoothstep(0.0, 0.7, density) * 0.95 * smoothstep(0.015, 0.16, d.y);
	return lerp(sky, cloud, opacity);
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input)
{
	const float3 direction = Constants.RayForward.xyz + input.Ndc.x * Constants.RayRight.xyz + input.Ndc.y * Constants.RayUp.xyz;
	FragmentOutput output;
#if SKY_CUBEMAP
	const float3 d = EnvironmentRotateLookup(normalize(direction), Constants.RayUp.w);
	output.Color = float4(SkyCube.SampleLevel(SkySampler, float3(d.x, d.y, -d.z), 0.0).rgb * Constants.RayRight.w, 1.0);
#else
	const float3 d = EnvironmentRotateLookup(normalize(direction), Constants.RayUp.w);
	output.Color = float4(AddClouds(EvaluateSky(d), d), 1.0);
#endif
	return output;
}
