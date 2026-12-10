// GGX-prefiltered specular environment (item 61): one dispatch per destination mip,
// z the face (Face + z; Destination is an array view of the mip's faces from Face). Mip m holds roughness m / (mips - 1); roughness 0 copies the
// source at lod 0, the rest importance-sample the GGX lobe with N = V = R and read
// the source mip chosen by filtered importance sampling. Mirrors
// Environment::PrefilterDirection; bindings follow EnvironmentPrefilterBindings.
#include "Environment/EnvironmentCommon.slang"

#ifndef PREFILTER_KEEP_ALPHA
#define PREFILTER_KEEP_ALPHA 0
#endif

struct PrefilterConstants
{
	uint Face;
	uint Size;
	float Roughness;
	uint SampleCount;
	uint SourceSize;
	uint SourceMipCount;
	// PREFILTER_KEEP_ALPHA (reflection probes): the cube slots filtered, 4 bits each (slots
	// 0..7 in x, 8..15 in y); z = slot index * 6 + face, every probe in one dispatch.
	uint2 Slots;
};

[[vk::push_constant]] ConstantBuffer<PrefilterConstants> Constants;
#if PREFILTER_KEEP_ALPHA
[[vk::binding(0, 0)]] TextureCubeArray<float4> Source; // Every probe's source cube.
#else
[[vk::binding(0, 0)]] TextureCube<float4> Source;
#endif
[[vk::binding(1, 0)]] SamplerState SourceSampler;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> Destination;

#if PREFILTER_KEEP_ALPHA
static uint cube; // This thread's probe slot.
float4 SampleSource(float3 direction, float lod)
{
	return Source.SampleLevel(SourceSampler, float4(direction, float(cube)), lod);
}
#else
float4 SampleSource(float3 direction, float lod)
{
	return Source.SampleLevel(SourceSampler, direction, lod);
}
#endif

float3 Prefilter(float3 normal)
{
	if (Constants.Roughness <= 0.0 || Constants.SampleCount == 0)
	{
		return SampleSource(normal, 0.0).rgb;
	}
	const float roughness = clamp(Constants.Roughness, StandardPbrMinPerceptualRoughness, 1.0);
	const float alpha = roughness * roughness;
	float3 sum = float3(0.0, 0.0, 0.0);
	float weight = 0.0;
	for (uint i = 0; i < Constants.SampleCount; ++i)
	{
		const float3 local = EnvironmentImportanceSampleGgx(EnvironmentHammersley(i, Constants.SampleCount), alpha);
		const float3 halfVector = EnvironmentTangentToWorld(local, normal);
		const float nDotH = local.z;
		const float3 light = 2.0 * nDotH * halfVector - normal;
		const float nDotL = dot(normal, light);
		if (nDotL > 0.0)
		{
			const float lod = EnvironmentPrefilterSourceLod(nDotH, alpha, Constants.SampleCount, Constants.SourceSize, Constants.SourceMipCount);
			sum += SampleSource(light, lod).rgb * nDotL;
			weight += nDotL;
		}
	}
	return weight > 0.0 ? sum / weight : SampleSource(normal, 0.0).rgb;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Size || id.y >= Constants.Size)
	{
		return;
	}
#if PREFILTER_KEEP_ALPHA
	const uint index = id.z / 6u;
	const uint face = id.z % 6u;
	cube = ((index < 8u ? Constants.Slots.x : Constants.Slots.y) >> ((index & 7u) * 4u)) & 15u;
	const float3 normal = EnvironmentCubeTexelDirection(face, id.x, id.y, Constants.Size);
	// Reflection probes (ReflectionProbePrefilter): alpha carries the captured distance
	// along the texel's own direction (parallax correction), unfiltered.
	Destination[uint3(id.xy, cube * 6u + face)] = float4(Prefilter(normal), SampleSource(normal, 0.0).a);
#else
	const float3 normal = EnvironmentCubeTexelDirection(Constants.Face + id.z, id.x, id.y, Constants.Size);
	Destination[id] = float4(Prefilter(normal), 1.0);
#endif
}
