// Cinema's offline path tracer: one sample a pixel per dispatch, with hardware ray queries.
// Neon tubes and softboxes are sampled as lights; water refracts, absorbs and foams; concrete,
// steel and paint are procedural, wet where the liquid solver says water has touched them.

struct ShotConstants
{
	float4 Eye[2];	   // Shutter open and close; w: tangent of half the vertical field of view.
	float4 Right[2];   // w: width / height.
	float4 Up[2];	   // w: lens radius (metres).
	float4 Forward[2]; // w: focus distance.
	uint Width;
	uint Height;
	uint Seed;
	uint TubeCount;
	uint RectCount;
	uint MaxBounces;
	float Haze;		// Scattering a metre.
	float TubePick; // Chance of sampling a tube instead of a softbox.
	float3 WetOrigin;
	float WetCell;
	uint3 WetGrid;
	float Damp; // Wetness everywhere before the wave.
	float4 Ambient;
};

struct Tube
{
	float3 A;
	float Radius;
	float3 B;
	uint Group;
	float Cdf; // Running sum of the chance of picking this one.
	float Pick;
	float2 Padding;
};

struct SoftBox
{
	float3 Center;
	float Pick;
	float3 U; // Half extents.
	float Cdf;
	float3 V;
	float Padding;
	float3 Emission; // Towards cross(U, V).
	float Padding2;
};

struct Vertex
{
	float3 Position;
	uint Packed; // Octahedral normal, 12 bits an axis; material or foam in the top byte.
};

[[vk::binding(0, 0)]] RaytracingAccelerationStructure Scene;
[[vk::binding(1, 0)]] StructuredBuffer<ShotConstants> Shot;
[[vk::binding(2, 0)]] StructuredBuffer<Vertex> StaticVertices;
[[vk::binding(3, 0)]] StructuredBuffer<uint> StaticIndices;
[[vk::binding(4, 0)]] StructuredBuffer<Vertex> TubeVertices;
[[vk::binding(5, 0)]] StructuredBuffer<uint> TubeIndices;
[[vk::binding(6, 0)]] StructuredBuffer<Vertex> WaterVertices;
[[vk::binding(7, 0)]] StructuredBuffer<uint> WaterIndices;
[[vk::binding(8, 0)]] StructuredBuffer<Tube> Tubes;
[[vk::binding(9, 0)]] StructuredBuffer<SoftBox> SoftBoxes;
[[vk::binding(10, 0)]] StructuredBuffer<float4> TubeGlow; // By group: radiance now; w: how white the core looks.
[[vk::binding(11, 0)]] StructuredBuffer<float> Wet;
[[vk::binding(12, 0)]] RWStructuredBuffer<float4> ColorEven;
[[vk::binding(13, 0)]] RWStructuredBuffer<float4> ColorOdd;
[[vk::binding(14, 0)]] RWStructuredBuffer<float4> FeatureNormal; // w: distance.
[[vk::binding(15, 0)]] RWStructuredBuffer<float4> FeatureAlbedo;
[[vk::binding(16, 0)]] RWStructuredBuffer<float4> HazeSum;

struct TraceConstants
{
	uint Sample;
	float Shutter; // 0..1.
	uint2 Padding;
};

[[vk::push_constant]] ConstantBuffer<TraceConstants> Push;

static const float Pi = 3.14159265;
static const uint MaskSolid = 1u;
static const uint MaskTube = 2u;
static const uint MaskWater = 4u;
static const float WaterIor = 1.33;
static const float3 WaterAbsorb = float3(1.7, 0.50, 0.32);

static uint RandomState;

uint Hash(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	return x ^ (x >> 16);
}

float Random()
{
	RandomState = RandomState * 747796405u + 2891336453u;
	const uint word = ((RandomState >> ((RandomState >> 28u) + 4u)) ^ RandomState) * 277803737u;
	return float((word >> 22u) ^ word) * 2.3283064e-10;
}

float3 Unpack(uint packed)
{
	float2 f = float2(packed & 4095u, (packed >> 12) & 4095u) / 4095.0 * 2.0 - 1.0;
	float3 n = float3(f, 1.0 - abs(f.x) - abs(f.y));
	const float t = saturate(-n.z);
	n.xy += select(n.xy >= 0.0, -t, t);
	return normalize(n);
}

void Basis(float3 n, out float3 t, out float3 b)
{
	const float s = n.z >= 0.0 ? 1.0 : -1.0;
	const float a = -1.0 / (s + n.z);
	const float c = n.x * n.y * a;
	t = float3(1.0 + s * n.x * n.x * a, s * c, -s * n.x);
	b = float3(c, s + n.y * n.y * a, -n.y);
}

float3 CosineDirection(float3 n)
{
	const float r = sqrt(Random());
	const float phi = 2.0 * Pi * Random();
	float3 t;
	float3 b;
	Basis(n, t, b);
	return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(1.0 - r * r, 0.0)));
}

float Luminance(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// Procedural surfaces.

float Noise3(float3 p)
{
	const int3 i = int3(floor(p));
	const float3 f = p - float3(i);
	const float3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
	float v[8];
	for (int k = 0; k < 8; ++k)
	{
		const int3 c = i + int3(k & 1, (k >> 1) & 1, k >> 2);
		v[k] = float(Hash(uint(c.x) * 73856093u ^ uint(c.y) * 19349663u ^ uint(c.z) * 83492791u)) * 2.3283064e-10;
	}
	return lerp(lerp(lerp(v[0], v[1], u.x), lerp(v[2], v[3], u.x), u.y), lerp(lerp(v[4], v[5], u.x), lerp(v[6], v[7], u.x), u.y), u.z);
}

float Fbm(float3 p, int octaves)
{
	float sum = 0.0;
	float weight = 0.5;
	for (int i = 0; i < octaves; ++i)
	{
		sum += Noise3(p) * weight;
		p = p * 2.03 + 17.31;
		weight *= 0.5;
	}
	return sum;
}

struct Surface
{
	float3 Diffuse;
	float3 Specular; // Reflectance head on.
	float Roughness;
	float Film;			 // Water on it.
	float FilmRoughness;
	float3 Normal;	   // Of the base.
	float3 FilmNormal;
};

float ConcreteHeight(float3 p)
{
	// Sand, trowel marks and air pits.
	const float fine = Fbm(p * 95.0, 3);
	const float broad = Fbm(p * 11.0, 3);
	const float cell = Noise3(p * 38.0 + 91.0);
	const float pits = smoothstep(0.80, 0.93, cell) * smoothstep(0.35, 0.6, Noise3(p * 5.0 + 7.0));
	return fine * 0.0013 + broad * 0.0050 - pits * 0.0050;
}

float SteelHeight(float3 p)
{
	return Fbm(p * 60.0, 3) * 0.0007 + Noise3(p * float3(6.0, 6.0, 6.0)) * 0.0022;
}

float3 Bump(float3 n, float3 gradient)
{
	return normalize(n - (gradient - n * dot(gradient, n)));
}

float WetnessAt(float3 p, float3 n)
{
	const ShotConstants s = Shot[0];
	const float3 g = (p - s.WetOrigin) / s.WetCell;
	float2 at;
	uint2 size;
	uint offset = 0u;
	if (n.y > 0.7 && p.y < 0.3)
	{
		at = g.xz;
		size = s.WetGrid.xz;
		offset = s.WetGrid.x * s.WetGrid.y;
	}
	else
	{
		at = g.xy;
		size = s.WetGrid.xy;
	}
	at = clamp(at, 0.0, float2(size) - 1.001);
	const uint2 i = uint2(at);
	const float2 f = at - float2(i);
	const uint k = offset + i.x + size.x * i.y;
	return lerp(lerp(Wet[k], Wet[k + 1u], f.x), lerp(Wet[k + size.x], Wet[k + size.x + 1u], f.x), f.y);
}

Surface Shade(uint material, float3 p, float3 n, bool underwater)
{
	Surface s;
	s.Film = 0.0;
	s.FilmRoughness = 0.1;
	s.FilmNormal = n;
	const float e = 0.0016;
	float puddle = 0.0;
	if (material == 0u) // Concrete.
	{
		const float h = ConcreteHeight(p);
		const float3 g = float3(ConcreteHeight(p + float3(e, 0, 0)) - h, ConcreteHeight(p + float3(0, e, 0)) - h, ConcreteHeight(p + float3(0, 0, e)) - h) / e;
		s.Normal = Bump(n, g * 0.85);
		const float tone = Fbm(p * float3(1.4, 1.1, 1.4) + 3.0, 5);
		const float streak = Fbm(p * float3(9.0, 0.55, 9.0) + 40.0, 4);
		const float speck = Noise3(p * 210.0);
		float3 c = lerp(float3(0.17, 0.17, 0.168), float3(0.37, 0.355, 0.33), smoothstep(0.25, 0.75, tone));
		c *= lerp(0.62, 1.08, smoothstep(0.28, 0.6, streak));
		c *= lerp(0.88, 1.08, speck);
		c = lerp(c, c * float3(0.80, 0.58, 0.40), smoothstep(0.58, 0.78, Fbm(p * float3(4.0, 0.8, 4.0) + 77.0, 4)) * 0.55); // Rust run down from the steel.
		c *= 0.55 + 0.45 * smoothstep(0.0020, 0.0052, h);
		s.Diffuse = c;
		s.Specular = 0.035;
		s.Roughness = 0.62;
		puddle = n.y > 0.7 ? smoothstep(0.42, 0.50, Fbm(p * float3(1.6, 0.0, 2.4) + 11.0, 4)) : 0.0;
	}
	else if (material == 1u || material == 2u) // Painted steel; bare bolts.
	{
		const float h = SteelHeight(p);
		const float3 g = float3(SteelHeight(p + float3(e, 0, 0)) - h, SteelHeight(p + float3(0, e, 0)) - h, SteelHeight(p + float3(0, 0, e)) - h) / e;
		s.Normal = Bump(n, g * 0.8);
		const float wear = Fbm(p * 7.0 + 23.0, 5);
		const float rust = smoothstep(material == 1u ? 0.56 : 0.60, 0.70, Fbm(p * float3(5.0, 2.6, 5.0) + 61.0, 5));
		const float bare = material == 2u ? 0.85 : smoothstep(0.55, 0.66, wear);
		s.Diffuse = lerp(float3(0.020, 0.023, 0.027), float3(0.012, 0.012, 0.012), bare);
		s.Specular = lerp(float3(0.10, 0.11, 0.12), float3(0.50, 0.50, 0.51), bare);
		s.Roughness = lerp(0.40, 0.30, bare) + 0.12 * Noise3(p * 31.0);
		const float3 rustColor = lerp(float3(0.16, 0.055, 0.020), float3(0.30, 0.12, 0.045), Noise3(p * 44.0));
		s.Diffuse = lerp(s.Diffuse, rustColor, rust);
		s.Specular = lerp(s.Specular, 0.04, rust);
		s.Roughness = lerp(s.Roughness, 0.75, rust);
	}
	else if (material == 3u) // Rubber and cable.
	{
		s.Normal = n;
		s.Diffuse = 0.018;
		s.Specular = 0.04;
		s.Roughness = 0.42;
	}
	else if (material == 4u) // Porcelain posts.
	{
		s.Normal = n;
		s.Diffuse = 0.55;
		s.Specular = 0.05;
		s.Roughness = 0.3;
	}
	else // Coated glass of an unlit tube.
	{
		s.Normal = n;
		s.Diffuse = float3(0.62, 0.64, 0.66);
		s.Specular = 0.0;
		s.Roughness = 1.0;
		s.Film = 1.0;
		s.FilmRoughness = 0.02;
		return s;
	}
	const float wet = saturate(max(WetnessAt(p, n), Shot[0].Damp * smoothstep(0.42, 0.62, Fbm(p * float3(1.7, 0.7, 1.7) + 5.0, 3)) + puddle * 0.9 * Shot[0].Damp * 2.0));
	if (underwater)
	{
		s.Diffuse *= material == 0u ? 0.62 : 1.0;
		s.Specular *= 0.4;
		return s;
	}
	if (wet > 0.01)
	{
		const float soaked = smoothstep(0.0, 0.6, wet);
		s.Diffuse *= material == 0u ? lerp(1.0, 0.46, soaked) : 1.0;
		s.Film = smoothstep(0.15, 0.75, wet);
		// The film fills the pores: smoother than the wall, broken into runs and beads.
		const float3 q = p * float3(26.0, 3.2, 26.0);
		const float de = 0.004;
		const float r0 = Fbm(q, 3);
		const float3 rg = float3(Fbm(q + float3(26.0 * de, 0, 0), 3) - r0, Fbm(q + float3(0, 3.2 * de, 0), 3) - r0, Fbm(q + float3(0, 0, 26.0 * de), 3) - r0) / de;
		const float level = n.y > 0.7 ? max(puddle, wet) : 0.0;
		s.FilmNormal = normalize(lerp(s.Normal, Bump(n, rg * 0.013), lerp(0.62, 0.97, soaked)));
		s.FilmNormal = normalize(lerp(s.FilmNormal, n, level * 0.93));
		s.FilmRoughness = lerp(0.24, 0.085, soaked) * (1.0 - level * 0.75);
	}
	return s;
}

// Microfacets (GGX).

float3 SampleGgx(float3 v, float3 n, float roughness)
{
	const float a = roughness * roughness;
	float3 t;
	float3 b;
	Basis(n, t, b);
	const float3 local = float3(dot(v, t), dot(v, b), max(dot(v, n), 1e-4));
	// Visible normals (spherical caps).
	const float3 w = normalize(float3(a * local.xy, local.z));
	const float phi = 2.0 * Pi * Random();
	const float z = (1.0 - Random()) * (1.0 + w.z) - w.z;
	const float r = sqrt(saturate(1.0 - z * z));
	const float3 c = float3(r * cos(phi), r * sin(phi), z) + w;
	const float3 m = normalize(float3(a * c.xy, max(c.z, 1e-6)));
	return normalize(t * m.x + b * m.y + n * m.z);
}

float SmithLambda(float cosine, float a)
{
	const float c2 = cosine * cosine;
	return 0.5 * (sqrt(1.0 + a * a * (1.0 - c2) / max(c2, 1e-7)) - 1.0);
}

float3 Fresnel(float3 f0, float cosine)
{
	return f0 + (1.0 - f0) * pow(saturate(1.0 - cosine), 5.0);
}

float FresnelDielectric(float cosine, float eta) // eta: ior from / ior to.
{
	const float s2 = eta * eta * (1.0 - cosine * cosine);
	if (s2 >= 1.0)
	{
		return 1.0;
	}
	const float t = sqrt(1.0 - s2);
	const float a = (eta * cosine - t) / (eta * cosine + t);
	const float b = (cosine - eta * t) / (cosine + eta * t);
	return 0.5 * (a * a + b * b);
}

// Light through the scene to a point: 0 behind solids; water in between tints and dims it, or stops it
// (dryOnly: softbox light through water is found by the paths water bends, which makes its caustics).
float3 Visibility(float3 from, float3 direction, float distance, bool dryOnly)
{
	RayDesc ray;
	ray.Origin = from;
	ray.Direction = direction;
	ray.TMin = 0.0;
	ray.TMax = distance;
	RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
	q.TraceRayInline(Scene, RAY_FLAG_NONE, MaskSolid | MaskWater, ray);
	float through = 0.0; // Metres of water: exits minus entries.
	float pass = 1.0;
	int crossings = 0;
	while (q.Proceed())
	{
		if (dryOnly)
		{
			q.CommitNonOpaqueTriangleHit();
			continue;
		}
		const uint i = q.CandidatePrimitiveIndex() * 3u;
		const Vertex a = WaterVertices[WaterIndices[i]];
		const Vertex b = WaterVertices[WaterIndices[i + 1u]];
		const Vertex c = WaterVertices[WaterIndices[i + 2u]];
		const float2 w = q.CandidateTriangleBarycentrics();
		const float3 normal = normalize(cross(b.Position - a.Position, c.Position - a.Position));
		const float facing = dot(normal, direction);
		const bool enters = facing < 0.0;
		through += (enters ? -1.0 : 1.0) * q.CandidateTriangleRayT();
		crossings += enters ? 1 : -1;
		const float foam = float(a.Packed >> 24) * (1.0 - w.x - w.y) + float(b.Packed >> 24) * w.x + float(c.Packed >> 24) * w.y;
		pass *= (1.0 - 0.75 * smoothstep(0.22, 0.95, foam / 255.0)) * (1.0 - pow(1.0 - abs(facing), 5.0)) * 0.98;
	}
	if (q.CommittedStatus() != COMMITTED_NOTHING)
	{
		return 0.0;
	}
	through += float(max(crossings, 0)) * distance;
	return pass * exp(-WaterAbsorb * max(through, 0.0));
}

struct LightSample
{
	float3 Direction;
	float Distance;
	float3 Radiance; // Over the chance of the sample, in solid angle.
	bool Box;
};

LightSample SampleLight(float3 p)
{
	const ShotConstants s = Shot[0];
	LightSample l;
	l.Radiance = 0.0;
	l.Box = true;
	l.Direction = float3(0, 1, 0);
	l.Distance = 1.0;
	const float pick = Random();
	if (Random() < s.TubePick)
	{
		uint low = 0u;
		uint high = s.TubeCount;
		while (low + 1u < high)
		{
			const uint middle = (low + high) / 2u;
			if (Tubes[middle - 1u].Cdf <= pick)
			{
				low = middle;
			}
			else
			{
				high = middle;
			}
		}
		const Tube t = Tubes[low];
		l.Box = false;
		if (t.Pick <= 0.0)
		{
			return l;
		}
		const float3 axis = t.B - t.A;
		const float size = length(axis);
		const float3 to = t.A + axis * Random() - p;
		const float d = length(to);
		l.Direction = to / d;
		l.Distance = max(d - t.Radius * 1.5, 0.0);
		const float side = length(cross(l.Direction, axis / size));
		const float reach = max(d, t.Radius * 1.5);
		l.Radiance = TubeGlow[t.Group].rgb * (2.0 * t.Radius * side * size / (reach * reach)) / (t.Pick * s.TubePick);
		return l;
	}
	for (uint i = 0; i < s.RectCount; ++i)
	{
		const SoftBox b = SoftBoxes[i];
		if (pick <= b.Cdf || i + 1u == s.RectCount)
		{
			const float3 to = b.Center + b.U * (Random() * 2.0 - 1.0) + b.V * (Random() * 2.0 - 1.0) - p;
			const float d2 = dot(to, to);
			const float3 n = cross(b.U, b.V);
			const float area = 4.0 * length(n);
			l.Distance = sqrt(d2);
			l.Direction = to / l.Distance;
			const float cosine = -dot(l.Direction, normalize(n));
			if (cosine > 0.0 && b.Pick > 0.0)
			{
				l.Radiance = b.Emission * (cosine * area / d2) / (b.Pick * (1.0 - s.TubePick));
			}
			return l;
		}
	}
	return l;
}

// Softboxes seen by a ray.
float3 SeenSoftBoxes(float3 origin, float3 direction, float distance)
{
	float3 sum = 0.0;
	for (uint i = 0; i < Shot[0].RectCount; ++i)
	{
		const SoftBox b = SoftBoxes[i];
		const float3 n = normalize(cross(b.U, b.V));
		const float facing = -dot(direction, n);
		if (facing <= 1e-4)
		{
			continue;
		}
		const float t = dot(origin - b.Center, n) / facing;
		if (t <= 0.0 || t >= distance)
		{
			continue;
		}
		const float3 at = origin + direction * t - b.Center;
		const float u = dot(at, b.U) / dot(b.U, b.U);
		const float v = dot(at, b.V) / dot(b.V, b.V);
		if (abs(u) < 1.0 && abs(v) < 1.0)
		{
			sum += b.Emission;
		}
	}
	return sum;
}

struct Path
{
	float3 Color;
	float3 Normal;
	float3 Albedo;
	float Depth;
	float3 Haze;
};

Path Trace(float3 origin, float3 direction)
{
	const ShotConstants shot = Shot[0];
	Path path;
	path.Color = 0.0;
	path.Normal = 0.0;
	path.Albedo = 0.0;
	path.Depth = 0.0;
	path.Haze = 0.0;
	float3 weight = 1.0;
	bool inWater = false;
	bool seesLights = false;	 // The last scattering was sharp: what this ray meets counts.
	bool sampledLights = false;	 // Lights were already added for the last scattering.
	bool refracted = false;		 // Went through water since: softbox light bent by it counts.
	bool gotAlbedo = false;
	uint scatterings = 0u;
	for (uint bounce = 0; bounce < shot.MaxBounces; ++bounce)
	{
		RayDesc ray;
		ray.Origin = origin;
		ray.Direction = direction;
		ray.TMin = 0.0;
		ray.TMax = 100.0;
		RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
		q.TraceRayInline(Scene, RAY_FLAG_NONE, 0xffu, ray);
		while (q.Proceed())
		{
		}
		const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
		const float t = hit ? q.CommittedRayT() : 100.0;
		if (bounce == 0u)
		{
			path.Depth = t;
			// One scattering in the damp air in front of what is seen.
			const float reach = min(t, 9.0);
			const float start = max(0.0, reach - 6.0);
			const float at = start + (reach - start) * Random();
			const float3 p = origin + direction * at;
			const LightSample l = SampleLight(p);
			if (any(l.Radiance > 0.0))
			{
				path.Haze = l.Radiance * Visibility(p, l.Direction, l.Distance, false) * (shot.Haze * (reach - start) / (4.0 * Pi));
				path.Haze *= min(1.0, 6.0 / max(Luminance(path.Haze), 1e-5));
			}
		}
		if (inWater)
		{
			weight *= exp(-WaterAbsorb * t);
		}
		if (bounce > 0u && (seesLights || (sampledLights && refracted)))
		{
			path.Color += weight * SeenSoftBoxes(origin, direction, t);
		}
		if (!hit)
		{
			path.Color += weight * shot.Ambient.rgb * (0.35 + 0.65 * saturate(direction.y * 0.5 + 0.5));
			break;
		}
		const uint instance = q.CommittedInstanceID();
		const uint i = q.CommittedPrimitiveIndex() * 3u;
		const float2 uv = q.CommittedTriangleBarycentrics();
		Vertex a;
		Vertex b;
		Vertex c;
		if (instance == 0u)
		{
			a = StaticVertices[StaticIndices[i]];
			b = StaticVertices[StaticIndices[i + 1u]];
			c = StaticVertices[StaticIndices[i + 2u]];
		}
		else if (instance == 1u)
		{
			a = TubeVertices[TubeIndices[i]];
			b = TubeVertices[TubeIndices[i + 1u]];
			c = TubeVertices[TubeIndices[i + 2u]];
		}
		else
		{
			a = WaterVertices[WaterIndices[i]];
			b = WaterVertices[WaterIndices[i + 1u]];
			c = WaterVertices[WaterIndices[i + 2u]];
		}
		const float3 p = origin + direction * t;
		float3 face = normalize(cross(b.Position - a.Position, c.Position - a.Position));
		float3 n = normalize(Unpack(a.Packed) * (1.0 - uv.x - uv.y) + Unpack(b.Packed) * uv.x + Unpack(c.Packed) * uv.y);
		if (bounce == 0u)
		{
			path.Normal = n;
		}

		if (instance == 2u)
		{
			const bool enters = dot(face, direction) < 0.0;
			const float foam = (float(a.Packed >> 24) * (1.0 - uv.x - uv.y) + float(b.Packed >> 24) * uv.x + float(c.Packed >> 24) * uv.y) / 255.0;
			if (!enters)
			{
				face = -face;
				n = -n;
			}
			n = dot(n, direction) < -0.02 ? n : normalize(n - direction * (dot(n, direction) + 0.02));
			const float cosine = saturate(-dot(n, direction));
			const float white = smoothstep(0.22, 0.95, foam) * 0.85;
			if (enters && Random() < white)
			{
				// Froth: scatters to both sides.
				if (!gotAlbedo)
				{
					path.Albedo = 0.9;
					gotAlbedo = true;
				}
				if (++scatterings > 3u)
				{
					break;
				}
				weight *= float3(0.90, 0.935, 0.95);
				const LightSample l = SampleLight(p);
				const float side = dot(l.Direction, face);
				if (any(l.Radiance > 0.0))
				{
					path.Color += weight * l.Radiance * Visibility(p + face * (side > 0.0 ? 2e-4 : -2e-4), l.Direction, l.Distance, l.Box) *
								  (abs(dot(l.Direction, n)) / (2.0 * Pi));
				}
				const bool back = Random() < 0.5;
				direction = CosineDirection(back ? -n : n);
				if ((dot(direction, face) < 0.0) != back)
				{
					direction = reflect(direction, face);
				}
				origin = p + face * (back ? -2e-4 : 2e-4);
				inWater = back;
				seesLights = false;
				sampledLights = true;
				refracted = false;
				continue;
			}
			const float eta = enters ? 1.0 / WaterIor : WaterIor;
			const float f = FresnelDielectric(cosine, eta);
			if (Random() < f)
			{
				direction = reflect(direction, n);
				if (dot(direction, face) < 0.0)
				{
					direction = normalize(direction - face * (2.0 * dot(direction, face)));
				}
				origin = p + face * 2e-4;
			}
			else
			{
				direction = refract(direction, n, eta);
				if (dot(direction, face) > 0.0)
				{
					direction = normalize(direction - face * (2.0 * dot(direction, face)));
				}
				origin = p - face * 2e-4;
				inWater = enters;
			}
			refracted = true;
			if (bounce == 0u && scatterings == 0u)
			{
				seesLights = true;
			}
			continue;
		}

		if (dot(face, direction) > 0.0)
		{
			face = -face;
		}
		if (dot(n, face) < 0.0)
		{
			n = -n;
		}
		const uint material = a.Packed >> 24;
		if (instance == 1u)
		{
			const float4 glow = TubeGlow[material - 16u];
			if (bounce == 0u || seesLights)
			{
				// The gas looks hottest through the middle of the tube.
				const float middle = pow(saturate(-dot(n, direction)), 2.0);
				path.Color += weight * lerp(glow.rgb * 0.55, glow.rgb + Luminance(glow.rgb) * glow.w, middle);
			}
		}
		Surface s = Shade(instance == 1u ? 16u : material, p, n, inWater);
		if (!gotAlbedo)
		{
			path.Albedo = s.Diffuse + s.Specular;
			gotAlbedo = true;
			if (bounce == 0u)
			{
				path.Normal = normalize(lerp(s.Normal, s.FilmNormal, s.Film));
			}
		}
		const float3 v = -direction;
		if (scatterings++ > 4u)
		{
			break;
		}

		if (s.Film > 0.0)
		{
			const float cosine = saturate(dot(s.FilmNormal, v));
			const float f = s.Film * (0.02 + 0.98 * pow(1.0 - cosine, 5.0));
			const float chance = clamp(f, 0.12 * s.Film, 0.9);
			if (Random() < chance)
			{
				const float3 m = SampleGgx(v, s.FilmNormal, max(s.FilmRoughness, 0.02));
				const float3 next = reflect(-v, m);
				if (dot(next, face) <= 0.0)
				{
					break;
				}
				const float a2 = s.FilmRoughness * s.FilmRoughness;
				const float fm = s.Film * (0.02 + 0.98 * pow(1.0 - saturate(dot(v, m)), 5.0));
				weight *= fm / chance * (1.0 + SmithLambda(cosine, a2)) / (1.0 + SmithLambda(cosine, a2) + SmithLambda(saturate(dot(next, s.FilmNormal)), a2));
				origin = p + face * 2e-4;
				direction = next;
				seesLights = true;
				sampledLights = false;
				refracted = false;
				continue;
			}
			weight *= (1.0 - f) / (1.0 - chance);
		}

		const float3 base = s.Normal;
		const float nv = max(dot(base, v), 1e-3);
		const float alpha = s.Roughness * s.Roughness;
		const float3 fv = Fresnel(s.Specular, nv);
		const float chance = clamp(Luminance(fv) / max(Luminance(fv) + Luminance(s.Diffuse), 1e-5), 0.0, 1.0);
		const LightSample l = SampleLight(p + face * 2e-4);
		const float nl = dot(base, l.Direction);
		if (nl > 0.0 && dot(face, l.Direction) > 0.0 && any(l.Radiance > 0.0))
		{
			const float3 h = normalize(v + l.Direction);
			const float nh = saturate(dot(base, h));
			const float a2 = alpha * alpha;
			const float dd = nh * nh * (a2 - 1.0) + 1.0;
			const float g = 1.0 / (1.0 + SmithLambda(nv, alpha) + SmithLambda(nl, alpha));
			const float3 fr = s.Diffuse / Pi * (1.0 - Luminance(fv)) + Fresnel(s.Specular, dot(v, h)) * (a2 / (Pi * dd * dd) * g / (4.0 * nv * nl));
			float3 add = weight * fr * nl * l.Radiance * Visibility(p + face * 2e-4, l.Direction, l.Distance, l.Box);
			const float cap = bounce == 0u ? 60.0 : 8.0;
			add *= min(1.0, cap / max(Luminance(add), 1e-5));
			path.Color += add;
		}
		float3 next;
		if (Random() < chance)
		{
			const float3 m = SampleGgx(v, base, s.Roughness);
			next = reflect(-v, m);
			const float lv = SmithLambda(nv, alpha);
			weight *= Fresnel(s.Specular, saturate(dot(v, m))) * (1.0 + lv) / (1.0 + lv + SmithLambda(max(dot(next, base), 1e-3), alpha)) / chance;
		}
		else
		{
			next = CosineDirection(base);
			weight *= s.Diffuse * (1.0 - Luminance(fv)) / (1.0 - chance);
		}
		if (dot(next, face) <= 0.0)
		{
			break;
		}
		origin = p + face * 2e-4;
		direction = next;
		seesLights = false;
		sampledLights = true;
		refracted = false;
		const float keep = saturate(max(weight.x, max(weight.y, weight.z)) * 1.5);
		if (bounce > 1u)
		{
			if (Random() >= keep)
			{
				break;
			}
			weight /= max(keep, 0.05);
		}
	}
	return path;
}

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const ShotConstants s = Shot[0];
	if (id.x >= s.Width || id.y >= s.Height)
	{
		return;
	}
	RandomState = Hash(id.x + id.y * s.Width + Hash(Push.Sample * 9781u + s.Seed * 6271u));
	const float k = Push.Shutter;
	// A Blackman-like pixel filter.
	const float r = 1.35 * sqrt(1.0 - sqrt(Random()));
	const float w = 2.0 * Pi * Random();
	const float2 pixel = float2(id.xy) + 0.5 + r * float2(cos(w), sin(w));
	const float2 ndc = float2(pixel.x / float(s.Width) * 2.0 - 1.0, 1.0 - pixel.y / float(s.Height) * 2.0);
	const float3 right = lerp(s.Right[0].xyz, s.Right[1].xyz, k);
	const float3 up = lerp(s.Up[0].xyz, s.Up[1].xyz, k);
	const float3 forward = lerp(s.Forward[0].xyz, s.Forward[1].xyz, k);
	const float tangent = lerp(s.Eye[0].w, s.Eye[1].w, k);
	const float3 ray = forward + right * (ndc.x * tangent * s.Right[0].w) + up * (ndc.y * tangent);
	const float focus = lerp(s.Forward[0].w, s.Forward[1].w, k);
	const float lens = s.Up[0].w * sqrt(Random());
	const float turn = 2.0 * Pi * Random();
	const float3 shift = right * (lens * cos(turn)) + up * (lens * sin(turn));
	const float3 eye = lerp(s.Eye[0].xyz, s.Eye[1].xyz, k) + shift;
	const Path path = Trace(eye, normalize(ray * focus - shift));
	const uint index = id.x + id.y * s.Width;
	float3 color = path.Color;
	if (any(isnan(color)) || any(isinf(color)))
	{
		color = 0.0;
	}
	color *= min(1.0, 90.0 / max(Luminance(color), 1e-5));
	if ((Push.Sample & 1u) == 0u)
	{
		ColorEven[index] += float4(color, 1.0);
	}
	else
	{
		ColorOdd[index] += float4(color, 1.0);
	}
	FeatureNormal[index] += float4(path.Normal, min(path.Depth, 30.0));
	FeatureAlbedo[index] += float4(path.Albedo, 1.0);
	HazeSum[index] += float4(any(isnan(path.Haze)) ? 0.0 : path.Haze, 1.0);
}
