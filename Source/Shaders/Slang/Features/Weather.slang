// Engine::Weather: rain streaks, snow flakes and rain splashes in the Forward+ transparent
// pass. Nothing is stored per particle: instance i is a hash of its world column cell and
// its index in it (see Weather.h), carried by the wind's summed drift, so the field is stable
// in the world as the camera moves.
// Instances [0, Grid.x) are falling particles, [Grid.x, Grid.x + Grid.w) splashes.

#include "Resources/DrawIndex.slang"
#include "Features/FeatureCommon.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct WeatherConstants
{
	float4 CameraTime; // Camera xyz, time.
	float4 Fall;	   // Rain speed, snow speed, band height, radius.
	float4 Shape;	   // Drop length, drop width, flake size, radians per pixel.
	float4 Motion;	   // Wind velocity x, z; snow fraction; opacity.
	float4 Color;	   // Lit colour scale rgb; intensity.
	float4 Occlusion;  // Origin x, z; cell size; size (0: none).
	uint4 Grid;		   // Particles drawn, columns per side, wind drift z (float bits), splashes drawn.
	float4 Splash;	   // Splash radius, size, cells per side, wind drift x.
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
	nointerpolation uint Kind : WEATHER_KIND; // 0 drop, 1 flake, 2 splash.
	nointerpolation float Seed : WEATHER_SEED; // A flake's shape, 0 to 1.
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
		const float size = Constants.Splash.y * (0.5 + age);
		const float width = max(size, distance * pixelAngle);
		const float fade = (1.0 - age) * saturate((Constants.Splash.x - distance) / (Constants.Splash.x * 0.3)) * size / width;
		const float3 center = float3(xz.x, surface + size * 0.5, xz.y);
		return Emit(center, float3(0.0, size * 0.5, 0.0), right * width, corner, fade * (1.0 - Constants.Motion.z) * 0.6, 2u);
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
	const float streak = Constants.Shape.x * speed / Constants.Fall.x;
	const float width = max(Constants.Shape.y, distance * pixelAngle * 1.2);
	const float alpha = edge * Constants.Motion.w * Constants.Shape.y / width;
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

[shader("fragment")]
ForwardTransparentTargets fragmentMain(VertexOutput input)
{
	float coverage;

	if (input.Kind == 0u)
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
	surface.Normal = input.Kind == 2u ? float3(0.0, 1.0, 0.0) : toCamera;
	surface.BaseColor = input.Kind == 1u ? float3(0.9, 0.92, 0.95) : float3(0.8, 0.84, 0.9);
	surface.Metallic = 0.0;
	surface.PerceptualRoughness = input.Kind == 1u ? 0.9 : 0.35;
	surface.Occlusion = 1.0;
	surface.Emissive = float3(0.0, 0.0, 0.0);
	surface.Alpha = alpha;
	surface.Discard = false;
	surface.Thin = false;
	ForwardLighting lit = ForwardLightSurface(surface, input.WorldPosition, input.Position.xy);
	lit.Radiance *= Constants.Color.rgb;
	return ForwardTransparentWrite(lit, alpha);
}
