// Muddy water in the opaque pass (Engine::MurkSurfaces, which has the same constants): a
// grid moved by a few Gerstner waves, with smaller waves in the normal only. Views through
// portals draw it too, so everything that depends on the view comes from Views[0].
#include "Resources/DrawIndex.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct MurkConstants
{
	float4 Rect;   // From x, z to x, z.
	float4 Params; // x: height; y: time; z: columns; w: rows.
	float4 Deep;   // w: amplitude.
	float4 Silt;   // w: seconds since the frame before.
};

[[vk::push_constant]] ConstantBuffer<MurkConstants> Constants;

static const uint QuadCorner[6] = { 0, 1, 2, 0, 2, 3 };
static const int WaveCount = 5;
// Which way each goes (a unit vector), its length and its height, in metres.
static const float4 Waves[5] = {
	float4(0.86, 0.51, 9.0, 0.105),
	float4(-0.39, 0.92, 6.2, 0.07),
	float4(0.6, -0.8, 4.1, 0.045),
	float4(-0.97, -0.24, 2.7, 0.026),
	float4(0.18, 0.98, 1.9, 0.014),
};
static const float Steepness = 0.75; // How much water gathers at the crests.

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 World : MURK_WORLD;
	float2 Rest : MURK_REST; // Where it is without waves.
	float4 CurrentClip : CURRENT_CLIP;
	float4 PreviousClip : PREVIOUS_CLIP;
};

// Phase of a wave. Longer ones are faster, as on deep water.
float MurkPhase(float4 wave, float2 rest, float time)
{
	const float k = 6.2831853 / wave.z;
	return k * dot(wave.xy, rest) - sqrt(9.81 * k) * 0.7 * time;
}

float3 MurkPoint(float2 rest, float time)
{
	float3 world = float3(rest.x, Constants.Params.x, rest.y);
	for (int i = 0; i < WaveCount; ++i)
	{
		const float phase = MurkPhase(Waves[i], rest, time);
		const float height = Waves[i].w * Constants.Deep.w;
		world.y += height * sin(phase);
		world.xz += Waves[i].xy * (height * Steepness * cos(phase));
	}
	return world;
}

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const uint corner = QuadCorner[vertexId % 6u];
	const uint quad = vertexId / 6u;
	const uint columns = uint(Constants.Params.z + 0.5);
	const float2 cell = float2(float(quad % columns), float(quad / columns)) +
		float2(corner == 1u || corner == 2u ? 1.0 : 0.0, corner >= 2u ? 1.0 : 0.0);
	VertexOutput output;
	output.Rest = lerp(Constants.Rect.xy, Constants.Rect.zw, cell / Constants.Params.zw);
	output.World = MurkPoint(output.Rest, Constants.Params.y);
	const ForwardClip clip = ForwardProjectWorld(output.World, MurkPoint(output.Rest, Constants.Params.y - Constants.Silt.w));
	output.Position = clip.Position;
	output.CurrentClip = clip.Current;
	output.PreviousClip = clip.Previous;
	return output;
}

float MurkHash(float2 p)
{
	const float3 q = frac(float3(p.xyx) * 0.1031);
	const float3 r = q + dot(q, q.yzx + 33.33);
	return frac((r.x + r.y) * r.z);
}

float MurkNoise(float2 p)
{
	const float2 cell = floor(p);
	const float2 f = frac(p);
	const float2 u = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(MurkHash(cell), MurkHash(cell + float2(1, 0)), u.x),
		lerp(MurkHash(cell + float2(0, 1)), MurkHash(cell + float2(1, 1)), u.x), u.y);
}

float MurkFbm(float2 p)
{
	return MurkNoise(p) * 0.5 + MurkNoise(p * 2.13 + 7.1) * 0.3 + MurkNoise(p * 4.37 + 19.7) * 0.2;
}

[shader("fragment")]
ForwardOpaqueTargets fragmentMain(VertexOutput input)
{
	const ForwardView view = Views[0];
	const float time = Constants.Params.y;
	const float2 rest = input.Rest;

	// The waves' normal, for every pixel.
	float3 normal = float3(0.0, 1.0, 0.0);
	float crest = 0.0;
	for (int i = 0; i < WaveCount; ++i)
	{
		const float phase = MurkPhase(Waves[i], rest, time);
		const float slope = Waves[i].w * Constants.Deep.w * 6.2831853 / Waves[i].z;
		normal.xz -= Waves[i].xy * (slope * cos(phase));
		normal.y -= Steepness * slope * sin(phase);
		crest += Steepness * slope * sin(phase);
	}

	// Small waves, until they are smaller than a pixel.
	const float pixel = max(length(fwidth(rest)), 1.0e-4);
	const float fine = saturate(1.0 - pixel * 2.5);
	if (fine > 0.0)
	{
		const float2 p = rest * 1.9 + float2(time * 0.5, -time * 0.35);
		const float2 q = rest * 4.3 - float2(time * 0.6, time * 0.75);
		const float apart = 0.08;
		const float here = MurkNoise(p) + 0.4 * MurkNoise(q);
		const float right = MurkNoise(p + float2(apart, 0.0)) + 0.4 * MurkNoise(q + float2(apart, 0.0));
		const float up = MurkNoise(p + float2(0.0, apart)) + 0.4 * MurkNoise(q + float2(0.0, apart));
		normal.xz -= float2(right - here, up - here) * (0.1 * fine / apart);
	}
	normal = normalize(normal);

	// Clouds of silt fold into the dark water, and thin scum collects in streaks.
	const float2 drift = rest * 0.16 + float2(time * 0.02, time * 0.012);
	const float2 fold = float2(MurkFbm(drift + 3.1), MurkFbm(drift * 1.3 + 11.9)) - 0.5;
	const float silt = smoothstep(0.3, 0.72, MurkFbm(drift * 1.7 + fold * 2.4));
	const float streaks = MurkFbm(rest * float2(0.5, 0.8) + fold * 5.0 - float2(0.0, time * 0.04));
	const float scum = smoothstep(0.62, 0.78, streaks + crest * 0.35) * lerp(1.0, MurkNoise(rest * 7.0 + fold * 3.0), 0.6 * fine);

	StandardPbrSurface surface;
	surface.Normal = normal;
	surface.BaseColor = lerp(lerp(Constants.Deep.rgb, Constants.Silt.rgb, silt), Constants.Silt.rgb * 1.9, scum * 0.6);
	surface.Metallic = 0.0;
	surface.PerceptualRoughness = lerp(0.1, 0.5, scum);
	surface.Occlusion = 1.0;
	// Light scatters in the silt of the crests.
	surface.Emissive = Constants.Silt.rgb * (0.05 + 0.1 * saturate(crest * 2.0));
	surface.Alpha = 1.0;
	surface.Discard = false;
	surface.Thin = false;
	const ForwardLighting lit = ForwardLightSurface(view, Grid[0], surface, input.World, input.Position.xy);
	return ForwardOpaqueWrite(lit, surface, ForwardNoObject, input.CurrentClip, input.PreviousClip);
}
