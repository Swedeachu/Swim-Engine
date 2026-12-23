// Ground and rock that never shows its texture repeating (MaterialDesc::LandTile): the colour is
// laid on from world space instead of the mesh's texture coordinates (from above, and from the
// sides where the land is steep, so nothing smears down a cliff), at two sizes turned against
// each other and mixed by noise, the larger one taking over with distance. Slow patches of
// lighter and darker, and strata in rock faces, run over all of it.
#ifndef SWIM_LAND_SURFACE_SLANG
#define SWIM_LAND_SURFACE_SLANG

static const float LandFar = 4.3; // The second size.

float LandHash(float3 p)
{
	float3 q = frac(p * 0.1031);
	q += dot(q, q.zyx + 31.32);
	return frac((q.x + q.y) * q.z);
}

float LandNoise(float3 p)
{
	const float3 i = floor(p);
	const float3 f = p - i;
	const float3 u = f * f * (3.0 - 2.0 * f);
	const float a = lerp(LandHash(i), LandHash(i + float3(1.0, 0.0, 0.0)), u.x);
	const float b = lerp(LandHash(i + float3(0.0, 1.0, 0.0)), LandHash(i + float3(1.0, 1.0, 0.0)), u.x);
	const float c = lerp(LandHash(i + float3(0.0, 0.0, 1.0)), LandHash(i + float3(1.0, 0.0, 1.0)), u.x);
	const float d = lerp(LandHash(i + float3(0.0, 1.0, 1.0)), LandHash(i + float3(1.0, 1.0, 1.0)), u.x);
	return lerp(lerp(a, b, u.y), lerp(c, d, u.y), u.z);
}

struct LandMix
{
	float3 Planes; // How much of the picture laid on along x, y and z (they add up to 1).
	float Large;   // How much of the larger size.
	float Shade;
};

LandMix LandOn(float3 position, float3 normal, float distance)
{
	LandMix mix;
	float3 w = abs(normal);
	w = pow(w, float3(6.0, 6.0, 6.0));
	w = select(w < 0.03 * (w.x + w.y + w.z), float3(0.0, 0.0, 0.0), w);
	mix.Planes = w / max(w.x + w.y + w.z, 1.0e-6);
	const float patch = LandNoise(position / 23.0);
	const float broad = LandNoise(position / 140.0 + 7.0);
	const float vast = LandNoise(position / 520.0 + 19.0);
	mix.Large = lerp(smoothstep(0.25, 0.75, patch) * 0.7, 0.92, smoothstep(70.0, 420.0, distance));
	const float steep = 1.0 - smoothstep(0.55, 0.85, abs(normal.y));
	const float strata = LandNoise(float3(position.x / 160.0, position.y / 5.5 + broad * 4.0, position.z / 160.0));
	mix.Shade = (0.78 + 0.22 * patch + 0.24 * broad + 0.2 * vast) * lerp(1.0, 0.74 + 0.5 * strata, steep) * 0.92;
	return mix;
}

// Texture coordinates of one plane (0 along x, 1 from above, 2 along z), `tile` metres to one.
float2 LandUv(float3 position, int plane, float tile, bool large)
{
	float2 uv = plane == 1 ? position.xz : plane == 0 ? float2(position.z, -position.y) : float2(position.x, -position.y);

	if (large)
	{
		// Turned 37 degrees seen from above; a face keeps its strata level.
		uv = plane == 1 ? float2(uv.x * 0.7986 - uv.y * 0.6018, uv.x * 0.6018 + uv.y * 0.7986) : uv + 17.3;
		uv /= LandFar;
	}

	return uv / tile;
}

#endif
