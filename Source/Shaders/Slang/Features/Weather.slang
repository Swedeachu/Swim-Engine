// Engine::Weather: rain streaks, snow flakes and rain splashes in the Forward+ transparent
// pass. Nothing is stored per particle: instance i is a hash of its world column cell and
// its index in it (see Weather.h), carried by the wind's summed drift, so the field is stable
// in the world as the camera moves.
// Instances [0, Grid.x) are falling particles, [Grid.x, Grid.x + Grid.w) splashes, the rest sheets
// of distant rain.

#define FORWARD_SCATTER
#include "Resources/DrawIndex.slang"
#include "Features/FeatureCommon.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct WeatherConstants
{
	float4 CameraTime; // Camera xyz, time.
	float4 Fall;	   // Rain speed, snow speed, band height, radius.
	float4 Shape;	   // Drop length (negative: ClearDrops), drop width (negative: LensFade), flake size, radians per pixel.
	float4 Motion;	   // Wind velocity x, z; snow fraction; opacity.
	float4 Color;	   // Lit colour scale rgb; intensity.
	float4 Occlusion;  // Origin x, z; cell size; size (0: none).
	uint4 Grid;		   // Particles drawn, columns per side, wind drift z (float bits), splashes drawn.
	float4 Splash;	   // Splash radius, size (negative: MistSheets), cells per side, wind drift x.
};

[[vk::push_constant]] ConstantBuffer<WeatherConstants> Constants;

[[vk::binding(0, 2)]] StructuredBuffer<float> OcclusionHeights;

static const float WeatherHidden = -1.0e8;

// Cells repeat every WeatherCellPeriod: the drift wraps on that period (Weather.cpp).
static const uint WeatherCellPeriod = 1024u;

float4 WeatherRandom(int2 cell, uint index)
{
	const uint2 wrapped = uint2(cell) & (WeatherCellPeriod - 1u);
	uint h = FeatureHash(wrapped.x * 73856093u ^ wrapped.y * 19349663u ^ index * 83492791u);
	float4 r;
	for (uint i = 0u; i < 4u; ++i)
	{
		h = FeatureHash(h + i);
		r[i] = float(h & 0xFFFFFFu) / 16777216.0;
	}
	return r;
}

// The top of what stops precipitation over xz, or WeatherHidden without a field there.
float WeatherOcclusion(float2 xz)
{
	const float size = Constants.Occlusion.w;
	if (size <= 0.0)
	{
		return WeatherHidden;
	}
	const float2 cell = floor((xz - Constants.Occlusion.xy) / Constants.Occlusion.z);
	if (any(cell < 0.0) || any(cell >= size))
	{
		return WeatherHidden;
	}
	return OcclusionHeights[uint(cell.y) * uint(size) + uint(cell.x)];
}

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 WorldPosition : WORLD_POSITION;
	float2 Uv : WEATHER_UV;
	float Alpha : WEATHER_ALPHA;
	nointerpolation uint Kind : WEATHER_KIND; // 0 drop, 1 flake, 2 splash, 3 veil (many far drops), 4 sheet of mist.
	nointerpolation float Seed : WEATHER_SEED; // A flake's shape, 0 to 1; a clear splash: its seed + age; a veil: its seed.
};

static const float2 QuadCorners[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };

VertexOutput Hidden()
{
	VertexOutput output;
	output.Position = float4(0.0, 0.0, -1.0, 1.0); // Outside the depth range: clipped.
	output.WorldPosition = float3(0.0, 0.0, 0.0);
	output.Uv = float2(0.0, 0.0);
	output.Alpha = 0.0;
	output.Kind = 0u;
	output.Seed = 0.0;
	return output;
}

// A quad centred on `center` spanning `axis` (half length) and `side` (half width).
VertexOutput Emit(float3 center, float3 axis, float3 side, float2 corner, float alpha, uint kind, float seed = 0.0)
{
	VertexOutput output;
	const float3 world = center + axis * corner.y + side * corner.x;
	output.Position = ForwardProjectWorld(world, world).Position;
	output.WorldPosition = world;
	output.Uv = corner;
	output.Alpha = alpha;
	output.Kind = kind;
	output.Seed = seed;
	return output;
}

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX, uint instanceInput : SWIM_INSTANCE_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const uint instance = DrawInstanceIndex(instanceInput);
	const float3 camera = Constants.CameraTime.xyz;
	const float time = Constants.CameraTime.w;
	const float2 corner = QuadCorners[vertexId % 6u];
	const float pixelAngle = Constants.Shape.w;
	const float intensity = Constants.Color.w;

	const bool misty = Constants.Splash.y < 0.0;

	if (instance >= Constants.Grid.x + Constants.Grid.w)
	{
		// A sheet of rain some way off: it stands in the world, sways a little, and comes and goes.
		const uint index = instance - Constants.Grid.x - Constants.Grid.w;
		const uint slot = (index * 101u) % 225u;
		const float cellSize = 14.0;
		const int2 cell = int2(floor(camera.xz / cellSize)) + int2(int(slot % 15u), int(slot / 15u)) - 7;
		const float4 r = WeatherRandom(cell, 7001u);
		float3 position;
		position.xz = (float2(cell) + r.xy) * cellSize + Constants.Motion.xy * sin(time * 0.11 + r.w * 6.2832) * 1.5;
		position.y = camera.y + (r.z - 0.45) * 16.0;
		const float3 away = position - camera;
		const float distance = length(away.xz);
		const float breath = 0.55 + 0.45 * sin(time * (0.2 + 0.2 * r.z) + r.x * 6.2832);
		const float alpha = smoothstep(9.0, 30.0, distance) * (1.0 - smoothstep(75.0, 98.0, distance)) * breath * Constants.Motion.w;

		if (alpha <= 0.004)
		{
			return Hidden();
		}

		const float3 axis = normalize(float3(Constants.Motion.x, -Constants.Fall.x, Constants.Motion.y));
		const float3 across = normalize(cross(axis, away));
		return Emit(position, axis * 15.0, across * (6.0 + 5.0 * r.w), corner, alpha, 4u, floor(r.y * 509.0));
	}

	if (instance >= Constants.Grid.x)
	{
		// A splash: a short-lived crown on the occluding surface.
		const uint index = instance - Constants.Grid.x;
		const uint side = uint(Constants.Splash.z);
		const uint total = side * side;
		const uint column = (index * 7919u) % total;
		const uint layer = index / total;
		const float cellSize = Constants.Splash.x * 2.0 / float(side);
		const int2 cell = int2(floor(camera.xz / cellSize)) + int2(int(column % side), int(column / side)) - int(side / 2u);
		const float4 r = WeatherRandom(cell, layer + 977u);
		const float period = 0.45 + 0.5 * r.z;
		const float age = frac(time / period + r.w) / 0.3;
		const float2 xz = (float2(cell) + r.xy) * cellSize;
		const float surface = WeatherOcclusion(xz);
		const float distance = length(xz - camera.xz);

		if (age >= 1.0 || surface <= WeatherHidden || abs(surface - camera.y) > Constants.Fall.z * 0.5 || distance > Constants.Splash.x)
		{
			return Hidden();
		}

		const float3 toCamera = normalize(camera - float3(xz.x, surface, xz.y));
		const float3 right = normalize(cross(float3(0.0, 1.0, 0.0), toCamera));
		const float size = abs(Constants.Splash.y) * (0.5 + age);
		const float width = max(size, distance * pixelAngle);
		const float fade = (1.0 - age) * saturate((Constants.Splash.x - distance) / (Constants.Splash.x * 0.3)) * size / width;
		const float3 center = float3(xz.x, surface + size * 0.5, xz.y);
		return Emit(center, float3(0.0, size * 0.5, 0.0), right * width, corner, fade * (1.0 - Constants.Motion.z) * 0.6, 2u,
			floor(r.x * 251.0) + min(age, 0.99));
	}

	const uint side = Constants.Grid.y;
	const uint total = side * side;
	const uint layer = instance / total;
	const uint column = ((instance % total) * 7919u) % total;
	const float radius = Constants.Fall.w;
	const float cellSize = radius * 2.0 / float(side);
	// Each particle is carried by the wind's drift so far (Weather::DrawGeometry sums it over
	// time) and falls at its own speed: its place depends on its cell, the drift and the time,
	// never on where the camera is, so moving (a step, a jump, view bob, a gust where you walk)
	// does not slide the field. The camera only picks which cells are drawn.
	const float2 drift = float2(Constants.Splash.w, asfloat(Constants.Grid.z));
	const int2 cell = int2(floor((camera.xz - drift) / cellSize)) + int2(int(column % side), int(column / side)) - int(side / 2u);
	const float4 r = WeatherRandom(cell, layer);
	const float4 r2 = WeatherRandom(cell, layer + 4099u);
	const bool snow = r2.x < Constants.Motion.z;
	const float speed = snow ? Constants.Fall.y * (0.75 + 0.5 * r2.y) : Constants.Fall.x * (0.9 + 0.2 * r2.y);
	const float height = Constants.Fall.z;
	const float top = camera.y + height * 0.5;

	// Falling through the band at its own phase.
	const float fall = frac((r.z * height - time * speed - (top - height)) / height);
	float3 position;
	position.xz = (float2(cell) + r.xy) * cellSize + drift;
	position.y = top - height + fall * height;
	const float2 wind = Constants.Motion.xy;

	if (snow)
	{
		position.x += sin(time * (0.8 + 0.6 * r2.z) + r.x * 6.2832) * 0.35;
		position.z += cos(time * (0.6 + 0.5 * r2.w) + r.y * 6.2832) * 0.35;
	}

	const float horizontal = length(position.xz - camera.xz);
	const float distance = length(position - camera);

	if (position.y < WeatherOcclusion(position.xz) || horizontal > radius || distance < 0.25)
	{
		return Hidden();
	}

	const float edge = saturate((radius - horizontal) / (radius * 0.35)) * saturate(fall * 6.0) * saturate((1.0 - fall) * 6.0) *
					   saturate((distance - 0.25) * 1.5);
	const float3 toCamera = (camera - position) / distance;

	if (snow)
	{
		// Facing the camera, turning slowly as it tumbles. Flakes right at the eye fade out:
		// that close they would fill the view as large out-of-focus blots.
		const float3 right = normalize(cross(float3(0.0, 1.0, 0.0), toCamera));
		const float3 up = cross(toCamera, right);
		const float turn = r.w * 6.2832 + time * (0.4 + 0.9 * r2.z) * (r2.y < 0.5 ? -1.0 : 1.0);
		const float3 spunRight = right * cos(turn) + up * sin(turn);
		const float3 spunUp = up * cos(turn) - right * sin(turn);
		const float size = Constants.Shape.z * (0.5 + r2.w * r2.w * 1.3);
		const float width = max(size, distance * pixelAngle * 1.2);
		const float closeFade = saturate((distance - 0.7) * 1.5);
		const float alpha = edge * closeFade * min(1.0, Constants.Motion.w * 2.6) * (size * size) / (width * width);
		return Emit(position, spunUp * width, spunRight * width, corner, alpha, 1u, r2.z);
	}

	const float3 velocity = float3(wind.x, -speed, wind.y);
	const float3 axis = normalize(velocity);
	const float3 across = normalize(cross(axis, toCamera));
	const bool clearDrops = Constants.Shape.x < 0.0;
	// Clear drops come in every size: the big ones fall faster, so they smear longer.
	const float bulk = clearDrops ? 0.55 + 0.9 * r2.w * r2.w : 1.0;
	const float streak = abs(Constants.Shape.x) * speed / Constants.Fall.x * bulk;
	const float dropWidth = abs(Constants.Shape.y) * bulk;

	if (clearDrops && r2.z < 0.08 && distance > 6.0)
	{
		// Too far for a drop to cover a pixel: a few cells carry a veil of them instead.
		const float veil = edge * saturate((distance - 6.0) / 5.0) * Constants.Motion.w;
		return Emit(position, axis * 1.5, across * 0.6, corner, veil, 3u, floor(r2.w * 997.0));
	}
	const float width = max(dropWidth, distance * pixelAngle * 1.2);
	// A drop close to the lens would cross the picture as a bar: clear ones fade in further out.
	const float lensFade = Constants.Shape.y >= 0.0 ? 1.0 : (clearDrops ? 0.12 * saturate(distance - 0.8) + 0.88 * smoothstep(1.5, 5.0, distance) : saturate(distance * 0.6 - 0.45));
	// In a mist of rain the near drops are only glimpsed, and never the brightest thing in view.
	const float glimpse = misty ? 0.1 + 0.9 * smoothstep(3.0, 13.0, distance) : 1.0;
	const float alpha = edge * lensFade * glimpse * Constants.Motion.w * dropWidth / width;
	return Emit(position, axis * (streak * 0.5), across * (width * 0.5), corner, alpha, 0u);
}

// A snow crystal in its quad (uv -1 to 1): six arms around a small plate, with side branches
// on the larger ones, or a clump of a few for the rest; signed distance in uv units (negative
// inside).
float FlakeDistance(float2 uv, float seed)
{
	const float sector = 3.14159265 / 3.0;
	const float r = length(uv);
	const float angle = atan2(uv.y, uv.x) + 6.2831853;
	const float folded = abs(fmod(angle, sector) - sector * 0.5);
	const float d = sector * 0.5 - folded; // Angle to the nearest arm.
	const float2 p = r * float2(cos(d), sin(d)); // x along that arm, y across it.

	if (seed < 0.25)
	{
		// A clump: a few crystals stuck together, rounded and irregular.
		const float2 a = uv - float2(0.25, 0.1);
		const float2 b = uv - float2(-0.2, 0.25);
		const float2 c = uv - float2(-0.05, -0.3);
		return min(min(length(a) - 0.45, length(b) - 0.38), length(c) - 0.34);
	}

	const float length0 = 0.85 + 0.12 * frac(seed * 7.0);
	const float armWidth = lerp(0.07, 0.13, frac(seed * 13.0));
	float distance = max(abs(p.y) - armWidth * (1.0 - 0.5 * p.x / length0), p.x - length0);
	// The plate in the middle: a hexagon.
	const float plate = lerp(0.18, 0.42, frac(seed * 3.0));
	distance = min(distance, r * cos(d) - plate);

	if (seed > 0.5)
	{
		// Side branches at 60 degrees, two pairs along each arm.
		for (int i = 0; i < 2; ++i)
		{
			const float start = lerp(0.35, 0.6, float(i)) * length0;
			const float branch = (0.4 - 0.15 * float(i)) * length0;
			const float2 q = float2(p.x - start, abs(p.y));
			const float along = dot(q, float2(0.5, 0.8660254));
			const float across = abs(dot(q, float2(-0.8660254, 0.5)));
			distance = min(distance, max(across - armWidth * 0.7, max(-along, along - branch)));
		}
	}

	return distance;
}

// Smooth noise, 0 to 1.
float WeatherNoise(float2 p, uint seed)
{
	const float2 whole = floor(p);
	float2 part = p - whole;
	part = part * part * (3.0 - 2.0 * part);
	float corners[4];
	[unroll]
	for (uint i = 0u; i < 4u; ++i)
	{
		const int2 at = int2(whole) + int2(int(i & 1u), int(i >> 1u));
		corners[i] = float(FeatureHash(uint(at.x) * 73856093u ^ uint(at.y) * 19349663u ^ seed * 83492791u) & 0xFFFFu) / 65535.0;
	}
	return lerp(lerp(corners[0], corners[1], part.x), lerp(corners[2], corners[3], part.x), part.y);
}

[shader("fragment")]
ForwardTransparentTargets fragmentMain(VertexOutput input)
{
	float coverage;
	const bool clearDrops = Constants.Shape.x < 0.0;

	if (input.Kind == 4u)
	{
		// Strands that run down the sheet at their own speeds, soft at every edge.
		const float time = Constants.CameraTime.w;
		const float2 uv = input.Uv;
		coverage = 0.0;
		[unroll]
		for (uint i = 0u; i < 3u; ++i)
		{
			const float across = (uv.x + 1.0) * (9.0 + 13.0 * float(i));
			const float down = (uv.y + 1.0) * (1.1 + 0.8 * float(i)) - time * (0.75 + 0.3 * float(i));
			coverage += WeatherNoise(float2(across, down), uint(input.Seed) + i * 977u) * (0.5 - 0.12 * float(i));
		}
		coverage = smoothstep(0.15, 1.25, coverage); // More air than strands.
		const float2 rim = saturate(1.0 - uv * uv);
		coverage *= rim.x * rim.x * rim.y * 0.32;
	}
	else if (input.Kind == 3u)
	{
		// The veil's drops: hair thin streaks at hashed places, never under a pixel wide.
		const float2 pixel = max(abs(float2(ddx(input.Uv.x), ddy(input.Uv.y))), 1.0e-4);
		coverage = 0.0;
		[unroll]
		for (uint i = 0u; i < 9u; ++i)
		{
			const uint h = FeatureHash(uint(input.Seed) * 31u + i);
			const float2 at = float2(float(h & 0xFFFFu), float(h >> 16)) / 65535.0;
			const float halfWidth = max(0.004, pixel.x * 0.6);
			const float x = (input.Uv.x - (at.x * 1.9 - 0.95)) / halfWidth;
			const float y = (input.Uv.y - (at.y * 1.6 - 0.8)) / 0.19;
			coverage += saturate(1.0 - x * x) * saturate(1.0 - y * y) * min(1.0, 0.004 / halfWidth + 0.25);
		}
	}
	else if (input.Kind == 2u && clearDrops)
	{
		// Beads thrown up by the impact, each on its own arc.
		const float age = frac(input.Seed);
		const float2 p = float2(input.Uv.x, input.Uv.y * 0.5 + 0.5);
		const float bead = max(0.055, fwidth(input.Uv.x) * 0.7);
		coverage = 0.0;
		[unroll]
		for (uint i = 0u; i < 6u; ++i)
		{
			const uint h = FeatureHash(uint(input.Seed) * 57u + i);
			const float2 launch = float2(float(h & 0xFFFFu), float(h >> 16)) / 65535.0;
			const float2 at = float2((launch.x * 2.0 - 1.0) * (0.15 + 0.8 * age), (1.4 + 2.2 * launch.y) * age * (1.0 - age));
			const float2 d = (p - at) / float2(bead, bead * 0.8);
			coverage += saturate(1.0 - dot(d, d)) * min(1.0, 0.055 / bead);
		}
	}
	else if (input.Kind == 0u)
	{
		// A streak: soft across, tapering toward its tail.
		coverage = (1.0 - input.Uv.x * input.Uv.x) * saturate(1.0 - abs(input.Uv.y)) * saturate(input.Uv.y * 0.5 + 0.8);
	}
	else if (input.Kind == 1u)
	{
		// Edges a pixel wide at any size. A flake only a few pixels across is a soft dot (its
		// shape would only shimmer).
		const float pixel = max(fwidth(input.Uv.x), fwidth(input.Uv.y));
		const float crystal = saturate(0.5 - FlakeDistance(input.Uv, input.Seed) / max(pixel, 1.0e-4)) * 1.5;
		const float disc = pow(saturate(1.0 - dot(input.Uv, input.Uv)), 1.5);
		coverage = lerp(crystal, disc, saturate((pixel - 0.15) / 0.25));
	}
	else
	{
		// A crown: a ring opening upward.
		const float2 p = float2(input.Uv.x, input.Uv.y * 0.5 + 0.5);
		const float r = length(float2(p.x, p.y * 1.6));
		coverage = saturate(1.0 - abs(r - 0.7) * 4.0) * saturate(1.0 - p.y);
	}

	const float alpha = saturate(coverage * input.Alpha);

	if (alpha <= 0.002)
	{
		discard;
	}

	StandardPbrSurface surface;
	const float3 toCamera = normalize(Views[0].CameraPosition - input.WorldPosition);
	const bool water = clearDrops && input.Kind != 1u;
	ForwardScatter = water; // Bright only with a lamp behind it; elsewhere little more than the air.
	surface.Normal = input.Kind == 2u && !water ? float3(0.0, 1.0, 0.0) : toCamera;
	surface.BaseColor = input.Kind == 1u ? float3(0.9, 0.92, 0.95) : (water ? float3(0.42, 0.44, 0.46) : float3(0.8, 0.84, 0.9));
	surface.Metallic = 0.0;
	surface.PerceptualRoughness = input.Kind == 1u ? 0.9 : 0.35;
	surface.Occlusion = 1.0;
	surface.Emissive = float3(0.0, 0.0, 0.0);
	surface.Alpha = alpha;
	surface.Discard = false;
	surface.Thin = false;
	ForwardLighting lit = ForwardLightSurface(surface, input.WorldPosition, input.Position.xy);

	if (input.Kind == 4u)
	{
		// Grey night air with a hint of the lamps near it: a sheet is far too big for a sign to
		// light it all up.
		const float3 weights = float3(0.2126, 0.7152, 0.0722);
		const float3 lamps = max(lit.Radiance - lit.Indirect, 0.0);
		const float strength = dot(lamps, weights) + 1.0e-6;
		const float limit = dot(lit.Indirect, weights) * 3.5;
		lit.Radiance = lit.Indirect * 2.3 + lerp(float3(1.0, 1.0, 1.0), lamps / strength, 0.45) * (limit * strength / (strength + limit * 2.0));
	}

	lit.Radiance *= Constants.Color.rgb;
	return ForwardTransparentWrite(lit, alpha);
}
