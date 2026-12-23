// Rain on lit surfaces (RenderSettings::Rain, MaterialDesc::Rain): what the water does to a
// surface, worked out in world space inside the surface's own shader, with no textures.
//   - StandardMaterialFlagRainWorld (standing things): the wet darkens porous albedo and
//     glosses it, standing water collects in low spots of level ground and falling drops ring it,
//     and water runs down walls in wandering rivulets.
//   - StandardMaterialFlagRainBody (things that move): a wet sheen with beads, fixed to the
//     surface by its texture coordinates.
// rain: x wetness 0..1, y drops falling 0..1, z seconds, w how much of level ground is puddle 0..1.
#ifndef SWIM_RAIN_SURFACE_SLANG
#define SWIM_RAIN_SURFACE_SLANG

float RainHash(float2 p)
{
	const float3 q = frac(float3(p.xyx) * 0.1031);
	const float d = dot(q, q.yzx + 33.33);
	return frac((q.x + d + q.y + d) * (q.z + d));
}

float RainNoise(float2 p)
{
	const float2 i = floor(p);
	float2 f = p - i;
	f = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(RainHash(i), RainHash(i + float2(1.0, 0.0)), f.x), lerp(RainHash(i + float2(0.0, 1.0)), RainHash(i + float2(1.0, 1.0)), f.x), f.y);
}

// Rings of drops landing in standing water: the surface's slope along x and z.
float2 RainRipples(float2 p, float time, float rate)
{
	float2 slope = float2(0.0, 0.0);
	for (uint layer = 0u; layer < 3u; ++layer)
	{
		const float size = 0.30 + 0.13 * float(layer);
		const float2 q = p / size + float2(17.3, 41.7) * float(layer);
		const float2 cell = floor(q);
		const float seed = RainHash(cell + float(layer) * 7.0);
		const float beat = time * (1.15 + 0.5 * seed) + seed * 9.0;
		const float round = floor(beat);
		const float age = beat - round;
		// Every beat the drop lands somewhere else in its cell, or nowhere.
		const float2 at = float2(RainHash(cell + round * 1.7), RainHash(cell.yx + round * 2.3 + 5.0)) * 0.4 + 0.3;
		const float falls = step(RainHash(cell + round * 3.1 + 11.0), rate);
		const float2 d = q - cell - at;
		const float r = length(d);
		const float front = age * 0.3;
		const float wave = sin((r - front) * 62.0) * exp(-abs(r - front) * 26.0);
		slope += d / max(r, 1.0e-3) * (wave * (1.0 - age) * (1.0 - age) * falls);
	}
	return slope;
}

struct RainWet
{
	float3 BaseColor;
	float Roughness;
	float3 Normal;
	float Occlusion;
};

// geometric: the surface's own normal before its normal map, facing the viewer. distance: to the eye.
RainWet RainOnSurface(float3 baseColor, float roughness, float3 normal, float metallic, float occlusion, float3 geometric, float3 world, float2 uv,
	bool body, float4 rain, float distance)
{
	RainWet wet;
	wet.BaseColor = baseColor;
	wet.Roughness = roughness;
	wet.Normal = normal;
	wet.Occlusion = occlusion;
	const float soaked = saturate(rain.x);
	// Rough, unmetallic stuff drinks the water and goes dark; paint and metal only shine.
	const float porous = saturate((roughness - 0.3) / 0.45) * (1.0 - metallic);

	if (body)
	{
		const float mottle = RainNoise(uv * 23.0);
		wet.BaseColor = baseColor * lerp(1.0, 0.72, soaked * porous);
		wet.Roughness = lerp(roughness, lerp(max(roughness * (0.4 + 0.35 * mottle), 0.08), roughness * (0.66 + 0.2 * mottle), porous), soaked);
		return wet;
	}

	const float level = smoothstep(0.86, 0.985, geometric.y);
	const float wall = 1.0 - smoothstep(0.2, 0.55, abs(geometric.y));
	const float patches = RainNoise(world.xz * 0.9 + world.y * 0.37);
	wet.BaseColor = baseColor * lerp(1.0, lerp(0.6, 0.4, patches), soaked * porous);
	wet.Roughness = lerp(roughness, clamp(roughness * lerp(0.62, 0.3, max(level, 0.35)) + 0.06 * patches, 0.07, 1.0), soaked);

	if (level > 0.0)
	{
		// Standing water in the hollows: ragged broad pools, a thin film round their rims.
		const float hollow = RainNoise(world.xz * 0.21) * 0.58 + RainNoise(world.xz * 0.71 + 19.0) * 0.29 + RainNoise(world.xz * 2.9 + 7.0) * 0.13;
		const float line = lerp(0.95, 0.34, saturate(rain.w));
		const float water = smoothstep(line - 0.05, line + 0.07, hollow) * level * soaked;
		const float film = max(water, 0.3 * soaked * level);
		const float detail = saturate(1.0 - distance / 26.0);
		float2 slope = float2(0.0, 0.0);
		if (detail > 0.0 && rain.y > 0.0)
		{
			slope = RainRipples(world.xz, rain.z, rain.y) * (0.34 * detail * film);
		}
		wet.BaseColor = lerp(wet.BaseColor, baseColor * 0.3, water);
		wet.Roughness = lerp(wet.Roughness, 0.035, water);
		wet.Occlusion = lerp(occlusion, 1.0, water);
		wet.Normal = normalize(lerp(normal, geometric, water * 0.96) + float3(slope.x, 0.0, slope.y));
	}
	else if (wall > 0.0 && distance < 34.0)
	{
		// Rivulets: each its own lane, wandering, broken into runs that slide down.
		const bool alongZ = abs(geometric.x) > abs(geometric.z);
		const float across = alongZ ? world.z : world.x;
		const float lane = across / 0.085 + 0.55 * sin(world.y * 1.9 + across * 0.7) + 0.2 * sin(world.y * 7.3);
		const float id = floor(lane);
		const float x = lane - id - 0.5;
		const float seed = RainHash(float2(id, 3.0));
		const float run = smoothstep(0.5, 0.82, RainNoise(float2(id * 7.13, world.y * 0.55 + rain.z * (0.35 + 0.9 * seed))));
		const float width = 0.16 + 0.2 * seed;
		const float bulge = saturate(1.0 - (x * x) / (width * width)) * run * soaked * wall * saturate(1.0 - distance / 34.0) * saturate(rain.y * 1.5);
		const float3 side = alongZ ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
		wet.Normal = normalize(normal + side * (x / width * bulge * 0.55));
		wet.Roughness = lerp(wet.Roughness, 0.06, bulge);
	}
	return wet;
}

#endif
