// Moving water as a plain surface material (MaterialDesc::Water): rivers, canals and seas that
// need no simulation. The surface's texture coordinates are WaterUvMetres to one, v downstream;
// waves of several sizes run over each other and drift with the current, so the light on them
// never stands still, and foam rides on the crests and streaks along the current.
//   seconds: a running clock; height: how choppy (1 a breeze); flow: the current, m/s;
//   distance: from the eye (far waves flatten into roughness).
#ifndef SWIM_WATER_SURFACE_SLANG
#define SWIM_WATER_SURFACE_SLANG

static const float WaterUvMetres = 12.0;

float WaterHash(float2 p)
{
	const float3 q = frac(float3(p.xyx) * 0.1031);
	const float d = dot(q, q.yzx + 33.33);
	return frac((q.x + d + q.y + d) * (q.z + d));
}

// Value noise in x, its slope in yz.
float3 WaterNoise(float2 p)
{
	const float2 i = floor(p);
	const float2 f = p - i;
	const float2 u = f * f * (3.0 - 2.0 * f);
	const float2 du = 6.0 * f * (1.0 - f);
	const float a = WaterHash(i);
	const float b = WaterHash(i + float2(1.0, 0.0));
	const float c = WaterHash(i + float2(0.0, 1.0));
	const float d = WaterHash(i + float2(1.0, 1.0));
	const float k = a - b - c + d;
	return float3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (float2(b - a, c - a) + k * u.yx));
}

struct WaterSurface
{
	float3 BaseColor;
	float Roughness;
	float3 Normal;
};

WaterSurface WaterOnSurface(float3 baseColor, float roughness, float3 normal, float3 tangent, float3 bitangent, float2 uv, float seconds, float height,
	float flow, float distance)
{
	const float2 p = uv * WaterUvMetres - float2(0.0, seconds * flow);
	float2 slope = float2(0.0, 0.0);
	float crest = 0.0;
	float frequency = 0.16;
	float weight = 0.42;
	float2 way = float2(0.8, 0.6);
	for (uint octave = 0u; octave < 4u; ++octave)
	{
		// Each size of wave travels its own way, the short ones slower (as deep water does).
		const float2 q = float2(dot(p, way), dot(p, float2(-way.y, way.x))) * float2(1.0, 0.62) * frequency;
		const float3 n = WaterNoise(q + float2(seconds * 1.15 * sqrt(frequency), float(octave) * 19.7));
		const float2 g = n.yz * float2(1.0, 0.62) * frequency;
		slope += (way * g.x + float2(-way.y, way.x) * g.y) * weight * 2.6;
		crest += n.x * (octave < 3u ? 0.3333 : 0.0);
		frequency *= 2.35;
		weight *= 0.46;
		way = float2(way.x * -0.35 - way.y * 0.9367, way.x * 0.9367 - way.y * 0.35);
	}
	const float near = 1.0 / (1.0 + distance * distance * 0.00006);
	slope *= height * (0.25 + 0.75 * near);
	const float streak = WaterNoise(float2(p.x * 0.75, p.y * (flow > 0.5 ? 0.1 : 0.5)) + crest * 1.5).x;
	const float foam = smoothstep(0.56, 0.74, crest) * smoothstep(0.45, 0.85, streak) * saturate(height);
	WaterSurface water;
	water.BaseColor = lerp(baseColor * (0.45 + 1.25 * crest), float3(0.62, 0.68, 0.7), foam * 0.75);
	water.Roughness = saturate(roughness + foam * 0.5 + (1.0 - near) * 0.12);
	water.Normal = normalize(normal - tangent * slope.x - bitangent * slope.y);
	return water;
}

#endif
