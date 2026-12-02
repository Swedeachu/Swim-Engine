// Hard light, fields, carrying streams, rays and inlaid trails in the Forward+ transparent
// pass, and things breaking into glowing tiles in the opaque pass (Engine::EnergySurfaces,
// which has the same layouts and vertex counts). Views through portals draw them too, so
// everything that depends on the view comes from Views[0]. Patterns are in metres along the
// path, so they go on from one run of a beam to the next, on the other side of a portal.
#include "Resources/DrawIndex.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct EnergyConstants
{
	uint Index;
	uint Batch; // 1: each six vertices are the next one.
	uint Reserved0;
	uint Reserved1;
};

[[vk::push_constant]] ConstantBuffer<EnergyConstants> Constants;

static const uint QuadCorner[6] = { 0, 1, 2, 0, 2, 3 };

float EnergyHash(float2 p)
{
	const float3 q = frac(float3(p.xyx) * 0.1031);
	const float3 r = q + dot(q, q.yzx + 33.33);
	return frac((r.x + r.y) * r.z);
}

float EnergyNoise(float2 p)
{
	const float2 cell = floor(p);
	const float2 f = frac(p);
	const float2 u = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(EnergyHash(cell), EnergyHash(cell + float2(1, 0)), u.x),
		lerp(EnergyHash(cell + float2(0, 1)), EnergyHash(cell + float2(1, 1)), u.x), u.y);
}

float EnergyFbm(float2 p)
{
	return EnergyNoise(p) * 0.55 + EnergyNoise(p * 2.07 + 11.3) * 0.3 + EnergyNoise(p * 4.21 + 3.7) * 0.15;
}

// The corner of a quad, -1..1.
float2 EnergyCorner(uint vertexId)
{
	const uint corner = QuadCorner[vertexId % 6u];
	return float2(corner == 1u || corner == 2u ? 1.0 : -1.0, corner >= 2u ? 1.0 : -1.0);
}

// One of a unit box's six faces: its normal, and the two axes across it.
void EnergyFace(uint face, out float3 normal, out float3 across, out float3 along)
{
	const float side = (face & 1u) == 0u ? 1.0 : -1.0;
	const uint axis = face / 2u;
	normal = float3(axis == 0u ? side : 0.0, axis == 1u ? side : 0.0, axis == 2u ? side : 0.0);
	across = axis == 0u ? float3(0, 1, 0) : float3(1, 0, 0);
	along = axis == 2u ? float3(0, 1, 0) : float3(0, 0, 1);
}

#ifndef ENERGY_DISSOLVE

struct EnergyRecord
{
	float4 Center; // w: its kind.
	float4 Right;
	float4 Up;
	float4 Forward;
	float4 Color;  // w: strength.
	float4 Accent; // w: flow.
	float4 Path;   // x: start; y: front; z: the number of openings; w: where they are in Touches.
};

[[vk::binding(0, 2)]] StructuredBuffer<EnergyRecord> Surfaces;
[[vk::binding(1, 2)]] StructuredBuffer<float4> Touches; // x: time, y: how many; then xyz, w: radius; then three for each opening.

static const uint KindDeck = 0u;
static const uint KindField = 1u;
static const uint KindStream = 2u;
static const uint KindRay = 3u;
static const uint KindTrail = 4u;
static const uint StreamSides = 48u;
static const uint StreamBody = StreamSides * 12u; // Vertices, then those of its filaments and motes.
static const uint Filaments = 4u;
static const uint FilamentPieces = 128u;
static const uint Motes = 1024u;
static const float MotesApart = 0.06; // Metres.
static const uint PartBody = 0u;
static const uint PartFilament = 1u;
static const uint PartMote = 2u;
static const float StreamEnd = 0.02; // Its ends are this far in, clear of the walls there.
static const float RaySheath = 9.0;	  // The sheath's radius, of the core's.

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 World : ENERGY_WORLD;
	float3 Local : ENERGY_LOCAL; // -1..1 along each of its axes. A ray: x across its ribbon.
	float3 Normal : ENERGY_NORMAL;
	nointerpolation uint Index : ENERGY_INDEX;
	nointerpolation float3 Face : ENERGY_FACE; // A stream: which way this flat side looks.
	nointerpolation uint Part : ENERGY_PART;   // Of a stream. Its filaments and motes have -1..1 across them in Local.xy,
	float2 Extra : ENERGY_EXTRA;			   // and here: how bright, and how far along (metres).
};

// A filament: where it is across the stream (1 is its edge) this far along. They wind in
// both directions, each with a curve of its own, and drift along slower than what it carries.
float2 FilamentAt(uint index, float along, float time, float flow)
{
	const float i = float(index);
	const float side = (index & 1u) == 0u ? 1.0 : -1.0;
	const float run = along - time * flow * 0.4;
	const float angle = side * run * (0.62 + 0.13 * i) + i * 1.7 + 0.5 * sin(run * 0.37 + i * 2.3);
	const float wide = 0.6 + 0.27 * sin(run * (0.41 + 0.07 * i) + i * 1.9);
	return float2(cos(angle), sin(angle)) * wide;
}

void StreamExtras(uint vertexId, EnergyRecord record, inout VertexOutput output)
{
	const float2 corner = EnergyCorner(vertexId);
	const float time = Touches[0].x;
	const float flow = record.Accent.w;
	const float total = length(record.Forward.xyz) * 2.0;
	const float3 from = record.Center.xyz - record.Forward.xyz;
	const float3 axis = record.Forward.xyz * 2.0 / max(total, 1.0e-3);
	output.Local = float3(corner, 0.0);
	output.Normal = axis;
	float3 world;
	if (vertexId < Filaments * FilamentPieces * 6u)
	{
		const uint index = vertexId / (FilamentPieces * 6u);
		const uint piece = (vertexId % (FilamentPieces * 6u)) / 6u;
		const float at = total * (float(piece) + corner.y * 0.5 + 0.5) / float(FilamentPieces);
		const float along = record.Path.x + at;
		const float2 p = FilamentAt(index, along, time, flow);
		const float2 ahead = FilamentAt(index, along + 0.05, time, flow);
		const float3 way = normalize(axis * 0.05 + record.Right.xyz * (ahead.x - p.x) + record.Up.xyz * (ahead.y - p.y));
		const float3 middle = from + axis * at + record.Right.xyz * p.x + record.Up.xyz * p.y;
		const float3 toCamera = Views[0].CameraPosition - middle;
		const float3 side = cross(way, toCamera);
		const float away = length(toCamera);
		// Never much thinner than a pixel: dimmer instead.
		const float width = max(0.05, away * 0.0042);
		world = middle + (dot(side, side) > 1.0e-8 ? normalize(side) : record.Right.xyz) * (corner.x * width);
		output.Part = PartFilament;
		output.Extra = float2((index < 2u ? 1.0 : 0.6) * (0.05 / width) * saturate(away * 1.5 - 0.3), along);
	}
	else
	{
		// Each has a place on the whole path, so it stays the same one on the other side of a portal.
		const uint index = (vertexId - Filaments * FilamentPieces * 6u) / 6u;
		const float moved = record.Path.x - time * flow;
		const float cell = floor(moved / MotesApart) + float(index);
		const float named = fmod(cell, 4096.0);
		const float one = EnergyHash(float2(named, 1.7));
		const float two = EnergyHash(float2(named, 5.3));
		const float three = EnergyHash(float2(named, 9.1));
		const float along = (cell + one) * MotesApart + time * flow;
		const float at = along - record.Path.x;
		const float angle = two * 6.2831853 + sin(time * (0.4 + one) + three * 20.0) * 0.35 + along * 0.12;
		const float wide = sqrt(three) * 0.92;
		const float3 middle = from + axis * at + (record.Right.xyz * cos(angle) + record.Up.xyz * sin(angle)) * wide;
		// Most of them are near where it starts. Further on ever more of them are left out.
		const float kept = lerp(0.22, 1.0, exp(-max(along - 1.0, 0.0) * 0.3));
		const float pick = EnergyHash(float2(named, 13.9));
		const float there = smoothstep(0.0, 0.08, kept - pick) * step(0.0, at) * step(at, total) * step(along, record.Path.y);
		const float size = (0.022 + 0.1 * pow(EnergyHash(float2(named, 17.3)), 3.0)) * there;
		const float3 toCamera = Views[0].CameraPosition - middle;
		const float away = max(length(toCamera), 1.0e-3);
		const float3 facing = toCamera / away;
		const float3 right = normalize(cross(abs(facing.y) > 0.99 ? float3(1, 0, 0) : float3(0, 1, 0), facing));
		world = middle + (right * corner.x + cross(facing, right) * corner.y) * (size * 1.8);
		output.Part = PartMote;
		output.Extra = float2((0.65 + 0.35 * sin(time * (2.0 + 3.0 * one) + two * 30.0)) * saturate(away * 1.5 - 0.4), along);
	}
	output.World = world;
	output.Position = ForwardProjectWorld(world, world).Position;
}

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const uint index = Constants.Index + (Constants.Batch != 0u ? vertexId / 6u : 0u);
	const EnergyRecord record = Surfaces[index];
	const uint kind = uint(record.Center.w + 0.5);
	const float2 corner = EnergyCorner(vertexId);
	VertexOutput output;
	output.Index = index;
	output.Face = float3(0.0, 1.0, 0.0);
	output.Part = PartBody;
	output.Extra = float2(0.0, 0.0);
	if (kind == KindStream && vertexId >= StreamBody)
	{
		StreamExtras(vertexId - StreamBody, record, output);
		return output;
	}
	if (kind == KindDeck)
	{
		float3 normal;
		float3 across;
		float3 along;
		EnergyFace(vertexId / 6u, normal, across, along);
		output.Local = normal + across * corner.x + along * corner.y;
		output.Normal =
			normalize(record.Right.xyz) * normal.x + normalize(record.Up.xyz) * normal.y + normalize(record.Forward.xyz) * normal.z;
	}
	else if (kind == KindField)
	{
		output.Local = float3(corner, 0.0);
		output.Normal = normalize(cross(record.Right.xyz, record.Up.xyz));
	}
	else if (kind == KindStream)
	{
		// The side, then a fan at each end. The flat sides touch the round volume from outside.
		const float step = 6.2831853 / float(StreamSides);
		const float outside = 1.0 / cos(step * 0.5);
		const float inset = 1.0 - min(StreamEnd / max(length(record.Forward.xyz), 1.0e-3), 0.5);
		const float3 right = normalize(record.Right.xyz);
		const float3 up = normalize(record.Up.xyz);
		const uint sideVertices = StreamSides * 6u;
		if (vertexId < sideVertices)
		{
			const float side = float(vertexId / 6u);
			const float angle = (side + corner.x * 0.5 + 0.5) * step;
			const float middle = (side + 0.5) * step;
			output.Local = float3(float2(cos(angle), sin(angle)) * outside, corner.y * inset);
			output.Normal = right * cos(angle) + up * sin(angle);
			output.Face = right * cos(middle) + up * sin(middle);
		}
		else
		{
			const uint atEnd = vertexId - sideVertices;
			const float end = atEnd >= StreamSides * 3u ? 1.0 : -1.0;
			const uint inFan = atEnd % (StreamSides * 3u);
			const uint point = inFan % 3u;
			const float angle = float(inFan / 3u + (point == 2u ? 1u : 0u)) * step;
			const float2 around = point == 0u ? float2(0.0, 0.0) : float2(cos(angle), sin(angle)) * outside;
			output.Local = float3(around, end * inset);
			output.Face = normalize(record.Forward.xyz) * end;
			output.Normal = output.Face;
		}
	}
	else if (kind == KindTrail)
	{
		output.Local = float3(corner.x, 0.0, corner.y);
		output.Normal = normalize(cross(record.Right.xyz, record.Forward.xyz));
	}
	else
	{
		const float3 middle = record.Center.xyz + record.Forward.xyz * corner.y;
		const float3 toCamera = Views[0].CameraPosition - middle;
		const float3 side = cross(record.Forward.xyz, toCamera);
		const float radius = length(record.Right.xyz) * RaySheath;
		output.World = middle + (dot(side, side) > 1.0e-10 ? normalize(side) : float3(1, 0, 0)) * (corner.x * radius);
		output.Local = float3(corner.x, 0.0, corner.y);
		output.Normal = normalize(toCamera + float3(0.0, 1.0e-5, 0.0));
		output.Position = ForwardProjectWorld(output.World, output.World).Position;
		return output;
	}
	output.World =
		record.Center.xyz + record.Right.xyz * output.Local.x + record.Up.xyz * output.Local.y + record.Forward.xyz * output.Local.z;
	output.Position = ForwardProjectWorld(output.World, output.World).Position;
	return output;
}

// x: how near things are (0..1); y: rings spreading from them.
float2 EnergyTouch(float3 world, float time)
{
	float2 sum = float2(0.0, 0.0);
	const uint count = min(uint(Touches[0].y + 0.5), 32u);
	for (uint i = 0; i < count; ++i)
	{
		const float4 touch = Touches[1u + i];
		const float reach = distance(world, touch.xyz) / touch.w;
		if (reach < 2.0)
		{
			const float near = pow(saturate(1.0 - reach * 0.5), 2.0);
			sum += float2(near, near * pow(0.5 + 0.5 * sin(reach * 22.0 - time * 9.0), 4.0));
		}
	}
	return saturate(sum);
}

// A line of this half width around each whole number, that fades instead of shimmering far off.
float EnergyLine(float value, float width)
{
	const float pixel = max(fwidth(value), 1.0e-4);
	const float away = abs(frac(value + 0.5) - 0.5);
	return (1.0 - smoothstep(width, width + pixel, away)) * saturate(0.2 / pixel);
}

// What fields, decks and streams are made of: thin filaments that fold as they drift past
// each other, mist, threads along x with sparks that run along them, and motes. In metres.
struct EnergyWeave
{
	float Veins;
	float Mist;
	float Thread;
	float Spark;
	float Mote;
};

EnergyWeave WeaveAt(float2 p, float stir, float time)
{
	const float2 pixel = max(fwidth(p), float2(1.0e-4, 1.0e-4));
	const float fine = saturate(1.4 - max(pixel.x, pixel.y) * 3.0);
	EnergyWeave weave;
	const float2 fold = float2(EnergyFbm(p * 0.8 + float2(time * 0.12, 0.0)), EnergyFbm(p * 0.8 + float2(7.0, -time * 0.1))) - 0.5;
	const float a = EnergyFbm(p * float2(1.5, 0.9) + fold * (2.2 + stir * 1.5) + float2(time * 0.22, time * 0.05));
	const float b = EnergyFbm(p * float2(1.1, 1.7) - fold * 1.8 + float2(-time * 0.16 + 5.0, time * 0.3));
	weave.Veins = fine * (pow(saturate(1.0 - abs(a - 0.5) * 11.0), 2.0) + 0.7 * pow(saturate(1.0 - abs(b - 0.5) * 13.0), 2.0)) +
		(1.0 - fine) * 0.3;
	weave.Mist = smoothstep(0.25, 0.8, a * 0.6 + b * 0.4);

	const float row = floor(p.y * 5.0);
	const float way = EnergyHash(float2(row, 3.0)) > 0.5 ? 1.0 : -1.0;
	weave.Thread = EnergyLine(p.y * 5.0 - 0.5, 0.02);
	weave.Spark =
		pow(frac(p.x * 0.16 * way - time * (0.25 + 0.3 * EnergyHash(float2(row, 1.0))) + EnergyHash(float2(row, 7.0))), 14.0);

	const float2 drift = p * 7.0 + float2(time * 0.35, -time * 0.9);
	const float2 cell = floor(drift);
	const float2 offset = float2(EnergyHash(cell), EnergyHash(cell + 31.0)) * 0.6 + 0.2;
	const float blink = 0.5 + 0.5 * sin(time * 4.0 + EnergyHash(cell + 11.0) * 40.0);
	weave.Mote = fine * (1.0 - smoothstep(0.0, 0.1, length(frac(drift) - offset))) * step(0.78, EnergyHash(cell + 5.0)) * blink;
	return weave;
}

// Long, soft swells of light that run along a path, no two alike (0..1).
float EnergyPulse(float run, float bend)
{
	const float swell = 0.5 + 0.5 * cos((run + bend) * 0.95);
	return pow(swell, 3.0) * (0.55 + 0.45 * EnergyNoise(float2(run * 0.15, 4.0)));
}

float4 ShadeDeck(EnergyRecord record, VertexOutput input, float along, float facing, float time)
{
	const float halfWidth = length(record.Right.xyz);
	const float x = input.Local.x * halfWidth;
	const float edge = (1.0 - abs(input.Local.x)) * halfWidth; // Metres.
	const float3 color = record.Color.rgb;
	const float3 pale = lerp(color, float3(1.0, 1.0, 1.0), 0.6);
	const float run = along - time * record.Accent.w;
	const float growing = record.Path.y < 1.0e5 ? exp(-max(record.Path.y - along, 0.0) * 2.0) : 0.0;
	const float pulse = EnergyPulse(along - time * record.Accent.w * 2.4, abs(x) * 1.3);

	// The thin sides: what is seen of it edge on.
	if (abs(dot(input.Normal, normalize(record.Up.xyz))) < 0.5)
	{
		return float4(pale * (2.0 + pulse * 2.6 + growing * 5.0), 0.9);
	}

	const float2 touch = EnergyTouch(input.World, time);
	const EnergyWeave weave = WeaveAt(float2(run, x), touch.x, time);
	const float glow = exp(-edge * 4.0);
	const float rail = exp(-edge * edge * 900.0);
	const float grazing = pow(1.0 - facing, 3.0);
	const float swirl = EnergyNoise(float2(run * 0.22, x * 0.7 + 3.0));
	const float3 body = lerp(color, record.Accent.rgb, smoothstep(0.25, 0.8, swirl));
	float3 light = body * (0.08 + 0.2 * weave.Mist + weave.Veins * (0.9 + 1.3 * touch.x) + weave.Thread * (0.12 + weave.Spark * 4.0) +
		0.55 * glow + 0.15 * grazing);
	light += lerp(color, record.Accent.rgb, 0.7) * (glow * (0.4 + weave.Veins) + weave.Mist * 0.12);
	light *= 0.75 + 1.25 * pulse;
	light += pale * (rail * (3.0 + 4.0 * pulse) + weave.Mote * 2.0 + weave.Spark * weave.Thread * 3.0 + weave.Veins * pulse * 0.7 +
		growing * 5.0 + exp(-along * 2.0) * 1.4 + touch.x * 0.35 + touch.y * 1.6);
	return float4(light, saturate(0.4 + 0.16 * weave.Mist + 0.2 * glow + 0.15 * grazing + 0.4 * rail + 0.12 * pulse + 0.1 * touch.x));
}

float4 ShadeField(EnergyRecord record, VertexOutput input, float facing, float time)
{
	const float2 size = float2(length(record.Right.xyz), length(record.Up.xyz));
	const float2 edge = (1.0 - abs(input.Local.xy)) * size;
	const float3 color = record.Color.rgb;
	const float3 pale = lerp(color, float3(1.0, 1.0, 1.0), 0.55);
	const float2 touch = EnergyTouch(input.World, time);
	const EnergyWeave weave = WeaveAt(input.Local.xy * size, touch.x, time); // Its threads are strung between the sides.
	const float sides = exp(-edge.x * 3.2);
	const float ends = exp(-edge.y * 7.0) * 0.4;
	const float flicker = 0.92 + 0.08 * EnergyNoise(float2(time * 9.0, 0.0));
	float3 light = color *
		(0.1 + 0.16 * weave.Mist + weave.Veins * (0.5 + 1.3 * touch.x) + weave.Thread * (0.1 + weave.Spark * 4.0) + ends);
	light += lerp(color, record.Accent.rgb, 0.7) * (sides * (0.9 + weave.Veins) + weave.Mist * 0.08);
	light += pale * (weave.Mote * 1.8 + weave.Spark * weave.Thread * 3.0 + touch.x * 0.45 + touch.y * 1.8 + exp(-edge.x * 26.0) * 2.5);
	light *= flicker * (0.8 + 0.5 * pow(1.0 - facing, 2.0));
	return float4(light, saturate(0.1 + weave.Mist * 0.08 + sides * 0.12 + touch.x * 0.15));
}

// The skin of a stream, that all of that runs along. Around it there is no seam: each half
// fades into the other, which has its own in the middle of the first.
float4 ShadeSkin(EnergyRecord record, VertexOutput input, float along, float facing, float time)
{
	const float radius = length(record.Right.xyz);
	const float2 around = normalize(input.Local.xy + float2(1.0e-5, 0.0));
	const float run = along - time * record.Accent.w * 0.55;
	const float2 touch = EnergyTouch(input.World, time);
	const float wind = run * 0.16; // It winds slowly.
	const EnergyWeave one = WeaveAt(float2(run, atan2(around.y, around.x) * radius + wind), touch.x, time);
	const EnergyWeave two = WeaveAt(float2(run + 37.0, atan2(-around.y, -around.x) * radius + wind + 19.0), touch.x, time);
	const float share = smoothstep(-0.45, 0.45, around.x);
	const float veins = lerp(two.Veins, one.Veins, share);
	const float mist = lerp(two.Mist, one.Mist, share);
	const float thread = lerp(two.Thread, one.Thread, share);
	const float sparks = lerp(two.Thread * two.Spark, one.Thread * one.Spark, share);
	const float mote = lerp(two.Mote, one.Mote, share);
	const float pulse = EnergyPulse(along - time * record.Accent.w, 0.9 * around.x + 0.7 * around.y);
	const float swirl = EnergyNoise(float2(run * 0.2, around.x * 0.9 + 4.0)) * 0.6 + EnergyNoise(float2(run * 0.17 + 9.0, around.y * 0.9)) * 0.4;
	const float limb = pow(1.0 - facing, 2.5);
	const float start = exp(-along * 0.5);

	const float3 color = record.Color.rgb;
	const float3 pale = lerp(color, float3(1.0, 1.0, 1.0), 0.6);
	const float3 body = lerp(color, record.Accent.rgb, smoothstep(0.25, 0.75, swirl));
	float3 light = body * (0.14 + 0.3 * mist + veins * (0.7 + 1.3 * touch.x) + thread * 0.1 + 0.3 * start);
	light += lerp(color, record.Accent.rgb, 0.7) * (limb * (0.6 + 0.6 * veins));
	light *= 0.7 + 1.5 * pulse;
	light += pale * (mote * 1.8 + sparks * 4.0 + veins * pulse * 0.8 + limb * pulse * 0.6 + touch.x * 0.3 + touch.y * 1.4);
	const float growing = record.Path.y < 1.0e5 ? exp(-max(record.Path.y - along, 0.0) * 2.0) : 0.0;
	light += pale * growing * 3.0;
	const float there = saturate((record.Path.y - along) * 4.0) * saturate((1.0 - abs(input.Local.z)) * length(record.Forward.xyz) * 8.0 + 0.4);
	return float4(light, 0.2 + 0.2 * mist + 0.3 * limb + 0.12 * pulse) * there;
}

// A smooth volume within its skin. Its near side shows the near half of what a ray passes through and its far
// side the rest, so what floats inside is in front of one and behind the other. From inside
// there is only the far side.
float4 ShadeStream(EnergyRecord record, VertexOutput input, float alongHere, float facing, float time)
{
	const float radius = length(record.Right.xyz);
	const float halfLength = length(record.Forward.xyz);
	const float3 axis = record.Forward.xyz / halfLength;
	const float3 right = normalize(record.Right.xyz);
	const float3 up = normalize(record.Up.xyz);
	const float3 eye = Views[0].CameraPosition - record.Center.xyz;
	const float3 ray = normalize(input.World - Views[0].CameraPosition);

	// Where the ray is inside the cylinder, then between its ends.
	const float2 from = float2(dot(eye, right), dot(eye, up));
	const float2 way = float2(dot(ray, right), dot(ray, up));
	const float a = max(dot(way, way), 1.0e-6);
	const float b = dot(from, way);
	const float c = dot(from, from) - radius * radius;
	const float inside = b * b - a * c;
	if (inside <= 0.0)
	{
		discard;
	}
	const float root = sqrt(inside);
	float first = (-b - root) / a;
	float last = (-b + root) / a;
	const float depth = dot(eye, axis);
	const float slope = dot(ray, axis);
	if (abs(slope) > 1.0e-5)
	{
		const float end0 = (-halfLength - depth) / slope;
		const float end1 = (halfLength - depth) / slope;
		first = max(first, min(end0, end1));
		last = min(last, max(end0, end1));
	}
	first = max(first, 0.0);
	if (last <= first)
	{
		discard;
	}
	const bool within = c < 0.0 && abs(depth) < halfLength;
	if (!within)
	{
		const float middle = (first + last) * 0.5;
		const bool nearSide = dot(input.Face, ray) < 0.0;
		first = nearSide ? first : middle;
		last = nearSide ? middle : last;
	}
	// Far along it, it is as thick as it gets.
	last = min(last, first + radius * 14.0);

	// Everything in here changes slowly, so a few steps are smooth.
	const int Steps = 14;
	const float stride = (last - first) / float(Steps);
	float thick = 0.0;
	float bright = 0.0;
	for (int i = 0; i < Steps; ++i)
	{
		const float t = first + (float(i) + 0.5) * stride;
		const float2 p = (from + way * t) / radius;
		const float along = record.Path.x + depth + slope * t + halfLength;
		const float run = along - time * record.Accent.w;
		const float there = saturate((record.Path.y - along) * 1.5);
		const float body = saturate(1.0 - dot(p, p));
		// Streaks are far longer than they are wide, so nothing in here goes across it.
		const float wisp = EnergyNoise(float2(p.x * 1.4 + 11.0, run * 0.16)) * EnergyNoise(float2(p.y * 1.4 - 5.0, run * 0.13 + 7.0));
		const float streak = EnergyNoise(float2(p.x * 4.5 + p.y * 1.3 + 3.0, run * 0.11 + 2.0)) *
			EnergyNoise(float2(p.y * 4.5 - p.x * 1.3 + 8.0, run * 0.14));
		const float start = exp(-along * 0.55);
		const float density = there * (0.2 + 0.8 * body) * (0.45 + 0.9 * wisp + 0.9 * start);
		thick += density * stride;
		bright += there * stride * (body * (0.2 + 1.6 * wisp) * 0.6 + 3.2 * smoothstep(0.3, 0.75, streak) + 2.4 * start * body);
	}
	// Thinner from inside, and on the way in, so whoever is carried can see the room.
	const float outside = max(smoothstep(0.7, 1.6, length(from) / radius), smoothstep(0.0, 1.0, (abs(depth) - halfLength) / radius));
	const float clear = lerp(0.28, 1.0, outside) / radius;
	thick *= clear;
	bright *= clear;

	const float3 color = record.Color.rgb;
	const float3 pale = lerp(color, float3(1.0, 1.0, 1.0), 0.6);
	const float cover = 1.0 - exp(-thick * 0.38);
	const float side = abs(dot(input.Face, axis)) < 0.5 ? 1.0 : 0.0;
	const float shine = 1.0 - exp(-bright * 0.3);
	const float3 light = lerp(record.Accent.rgb, color, cover) * (cover * 0.6 + shine * 0.5) + pale * (shine * shine * 0.5);

	// Its far side is fainter, and from inside all of it.
	const float seen = side * lerp(0.22, dot(input.Face, ray) < 0.0 ? 1.0 : 0.45, outside);
	const float4 skin = ShadeSkin(record, input, alongHere, facing, time) * seen;
	return float4(light * (1.0 - skin.a) + skin.rgb, saturate(cover * 0.16 * (1.0 - skin.a) + skin.a));
}

// Its filaments and motes only add light.
float4 ShadeStreamExtra(EnergyRecord record, VertexOutput input, float time)
{
	const float3 color = record.Color.rgb;
	const float3 pale = lerp(color, float3(1.0, 1.0, 1.0), 0.7);
	const float along = input.Extra.y;
	if (along > record.Path.y)
	{
		discard;
	}
	if (input.Part == PartMote)
	{
		const float d = dot(input.Local.xy, input.Local.xy);
		const float soft = exp(-d * 4.5) * saturate(1.0 - d);
		return float4((color * (soft * 2.6) + pale * (exp(-d * 26.0) * 5.0)) * input.Extra.x, 0.0);
	}
	const float x = input.Local.x;
	const float run = along - time * record.Accent.w;
	const float pulse = 0.35 + 1.3 * smoothstep(0.35, 0.85, EnergyNoise(float2(run * 0.35, 3.0)));
	const float fade = saturate(1.0 - abs(x));
	const float core = exp(-x * x * 55.0);
	const float halo = exp(-x * x * 5.0) * fade;
	return float4((pale * (core * 3.4) + color * (halo * 0.7)) * (pulse * input.Extra.x), 0.0);
}

// A channel inlaid in what it lies on, and what runs in it.
float4 ShadeTrail(EnergyRecord record, VertexOutput input, float along, float time)
{
	const uint openings = uint(record.Path.z + 0.5);
	for (uint i = 0; i < openings; ++i)
	{
		const uint first = uint(record.Path.w + 0.5) + i * 3u;
		const float3 right = Touches[first + 1u].xyz;
		const float3 up = Touches[first + 2u].xyz;
		const float3 offset = input.World - Touches[first].xyz;
		const float2 p = float2(dot(offset, right) / dot(right, right), dot(offset, up) / dot(up, up));
		if (dot(p, p) < 1.0 && abs(dot(offset, normalize(cross(right, up)))) < 0.15)
		{
			discard;
		}
	}
	const float width = length(record.Right.xyz);
	const float x = abs(input.Local.x);
	const float pixel = max(fwidth(x), 1.0e-4);
	const float channel = 1.0 - smoothstep(1.0 - pixel, 1.0, x);
	const float line = 1.0 - smoothstep(0.5 - pixel, 0.5 + pixel, x);
	const float lit = saturate((record.Path.y - along) * 6.0);

	// Once lit, dashes of light run toward what it works.
	const float run = along - time * record.Accent.w;
	const float dash = smoothstep(0.0, 0.5, frac(run * 0.7)) * (1.0 - smoothstep(0.9, 1.0, frac(run * 0.7)));
	const float head = record.Path.y < 1.0e5 ? exp(-abs(record.Path.y - along) * 5.0) : 0.0;
	const float3 color = record.Color.rgb;
	const float3 pale = lerp(color, float3(1.0, 1.0, 1.0), 0.5);
	const float3 dim = color * 0.16;
	const float3 glow = color * (1.5 + dash * 2.0) + pale * (dash * dash * 1.2);
	const float3 light = float3(0.012, 0.014, 0.018) * channel + line * (lerp(dim, glow, lit) + pale * (head * lit * 4.0));
	return float4(light, channel * 0.96);
}

float4 ShadeRay(EnergyRecord record, VertexOutput input, float along, float time)
{
	const float x = input.Local.x;
	const float3 color = record.Color.rgb;
	const float run = along - time * record.Accent.w;
	const float flicker =
		0.85 + 0.15 * EnergyNoise(float2(time * 31.0, 1.0)) + 0.25 * pow(EnergyNoise(float2(run * 1.4, 5.0)), 3.0);

	// Two threads of current wind around the core.
	float threads = 0.0;
	for (int i = 0; i < 2; ++i)
	{
		const float sway =
			sin(run * (5.0 + float(i) * 2.3) + float(i) * 2.1) * (0.2 + 0.16 * EnergyNoise(float2(run * 1.8, float(i) * 17.0)));
		threads += exp(-abs(x - sway) * 34.0) * (0.4 + 0.6 * EnergyNoise(float2(run * 3.0 + time * 6.0, float(i) * 5.0)));
	}
	const float core = exp(-x * x * RaySheath * RaySheath * 1.1);
	const float sheath = exp(-x * x * 14.0) * 0.55 + exp(-abs(x) * 5.0) * saturate(1.0 - abs(x)) * 0.35;
	const float beads = pow(frac(run * 0.7), 12.0) * exp(-x * x * 30.0);
	const float3 light = lerp(color, float3(1.0, 1.0, 1.0), 0.75) * (core * 14.0 + beads * 3.0) + color * (sheath * 1.7) +
		lerp(color, record.Accent.rgb, 0.6) * (threads * 2.6);
	return float4(light * (flicker * saturate((1.0 - abs(x)) * 4.0)), 0.0);
}

[shader("fragment")]
ForwardTransparentTargets fragmentMain(VertexOutput input)
{
	const EnergyRecord record = Surfaces[input.Index];
	const uint kind = uint(record.Center.w + 0.5);
	const float time = Touches[0].x;
	const float along = record.Path.x + (input.Local.z + 1.0) * length(record.Forward.xyz);
	if ((kind == KindDeck || kind == KindRay) && along > record.Path.y)
	{
		discard;
	}
	const float3 toCamera = normalize(Views[0].CameraPosition - input.World);
	const float facing = saturate(abs(dot(normalize(input.Normal), toCamera)));
	float4 shaded;
	if (kind == KindDeck)
	{
		shaded = ShadeDeck(record, input, along, facing, time);
	}
	else if (kind == KindField)
	{
		shaded = ShadeField(record, input, facing, time);
	}
	else if (kind == KindStream && input.Part != PartBody)
	{
		shaded = ShadeStreamExtra(record, input, time);
	}
	else if (kind == KindStream)
	{
		shaded = ShadeStream(record, input, along, facing, time);
	}
	else if (kind == KindTrail)
	{
		shaded = ShadeTrail(record, input, along, time);
	}
	else
	{
		shaded = ShadeRay(record, input, along, time);
	}
	const float strength = record.Color.w;
	ForwardTransparentTargets output;
	output.Color = float4(min(shaded.rgb, 64.0) * strength, shaded.a * saturate(strength));
	output.Indirect = float4(0.0, 0.0, 0.0, output.Color.a);
	output.Reflectance = output.Indirect;
	output.Specular = output.Indirect;
	return output;
}

#else

struct PieceRecord
{
	float4 Rows[3];
	float4 Color; // w: 1 for a ball.
	float4 Glow;  // w: amount.
	float4 Extra; // x: seed.
};

[[vk::binding(0, 2)]] StructuredBuffer<PieceRecord> Pieces;

static const uint BoxTiles = 9u;	 // Across each face.
static const uint BallTiles = 36u;	 // Around it, and half as many from pole to pole.
static const float Loosening = 0.34; // How much of the whole one tile takes.

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 World : PIECE_WORLD;
	float3 Local : PIECE_LOCAL;
	float3 Normal : PIECE_NORMAL;
	float2 Tile : PIECE_TILE;				   // -1..1 across its tile.
	nointerpolation float Loose : PIECE_LOOSE; // 0 in place, 1 gone.
	float4 CurrentClip : CURRENT_CLIP;
	float4 PreviousClip : PREVIOUS_CLIP;
};

float3 PieceRotate(float3 v, float3 axis, float angle)
{
	return v * cos(angle) + cross(axis, v) * sin(angle) + axis * (dot(axis, v) * (1.0 - cos(angle)));
}

float3 BallPoint(float2 uv)
{
	const float around = uv.x * 6.2831853;
	const float down = uv.y * 3.1415927;
	return float3(cos(around) * sin(down), cos(down), sin(around) * sin(down)) * 0.5;
}

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const PieceRecord piece = Pieces[Constants.Index];
	const uint tile = vertexId / 6u;
	const float2 corner = EnergyCorner(vertexId);
	float3 local;
	float3 middle;
	float3 normal;
	if (piece.Color.w > 0.5)
	{
		const float2 size = float2(1.0 / float(BallTiles), 2.0 / float(BallTiles));
		const float2 cell = float2(float(tile % BallTiles), float(tile / BallTiles));
		local = BallPoint((cell + corner * 0.5 + 0.5) * size);
		middle = BallPoint((cell + 0.5) * size);
		normal = normalize(local);
	}
	else
	{
		float3 across;
		float3 along;
		EnergyFace(tile / (BoxTiles * BoxTiles), normal, across, along);
		const uint inFace = tile % (BoxTiles * BoxTiles);
		const float2 cell = (float2(float(inFace % BoxTiles), float(inFace / BoxTiles)) + 0.5) / float(BoxTiles) - 0.5;
		middle = normal * 0.5 + across * cell.x + along * cell.y;
		local = middle + (across * corner.x + along * corner.y) * (0.5 / float(BoxTiles));
	}

	// It comes loose in patches that spread, each tile a little on its own.
	const float seed = piece.Extra.x;
	const float one = EnergyHash(float2(float(tile), seed));
	const float two = EnergyHash(float2(float(tile) + 0.5, seed + 3.0));
	const float patchy = EnergyFbm(middle.xy * 3.0 + middle.zz * float2(2.3, -1.7) + seed);
	const float when = saturate(patchy * 1.25 - 0.2) * 0.75 + one * 0.25;
	const float loose = saturate((piece.Glow.w * (1.0 + Loosening) - when) / Loosening);
	const float3 facing = normalize(middle);
	const float3 spin = normalize(float3(one - 0.5, two - 0.5, 0.3) + facing * 0.2);
	const float angle = loose * loose * (2.0 + 5.0 * two);
	local = middle + PieceRotate((local - middle) * (1.0 - loose * loose), spin, angle);
	const float3 turnedNormal = PieceRotate(normal, spin, angle);

	const float4 place = float4(local, 1.0);
	float3 world = float3(dot(piece.Rows[0], place), dot(piece.Rows[1], place), dot(piece.Rows[2], place));
	const float3 outward = float3(dot(piece.Rows[0].xyz, facing), dot(piece.Rows[1].xyz, facing), dot(piece.Rows[2].xyz, facing));
	world += outward * (loose * loose * (0.25 + 0.5 * one)) + float3(0.0, 1.0, 0.0) * (loose * loose * (0.15 + 0.45 * two));
	const float3 worldNormal =
		float3(dot(piece.Rows[0].xyz, turnedNormal), dot(piece.Rows[1].xyz, turnedNormal), dot(piece.Rows[2].xyz, turnedNormal));

	const ForwardClip clip = ForwardProjectWorld(world, world);
	VertexOutput output;
	output.Position = clip.Position;
	output.World = world;
	output.Local = local;
	output.Normal = worldNormal / max(length(worldNormal), 1.0e-6);
	output.Tile = corner;
	output.Loose = loose;
	output.CurrentClip = clip.Current;
	output.PreviousClip = clip.Previous;
	return output;
}

[shader("fragment")]
ForwardOpaqueTargets fragmentMain(VertexOutput input)
{
	const PieceRecord piece = Pieces[Constants.Index];
	const ForwardView view = Views[0];
	const float amount = piece.Glow.w;
	float3 normal = normalize(input.Normal);
	const bool inner = dot(normal, view.CameraPosition - input.World) < 0.0;
	normal = inner ? -normal : normal;

	// It chars as a glow spreads through cracks, then along the gaps between tiles. Loose
	// tiles are hot, and cool as they burn out.
	const float started = smoothstep(0.0, 0.18, amount);
	const float noise = EnergyFbm(input.Local.xy * 6.0 + input.Local.zz * float2(4.1, -3.3) + piece.Extra.x);
	const float cracks = pow(saturate(1.0 - abs(noise - 0.5) * (16.0 - 9.0 * amount)), 2.0) * started;
	const float2 gap = abs(input.Tile);
	const float seams = smoothstep(0.78, 1.0, max(gap.x, gap.y)) * smoothstep(0.02, 0.3, amount);
	const float hot = input.Loose > 0.0 ? 1.0 - input.Loose * 0.6 : 0.0;
	const float3 pale = lerp(piece.Glow.rgb, float3(1.0, 1.0, 1.0), 0.5);

	StandardPbrSurface surface;
	surface.Normal = normal;
	surface.BaseColor = lerp(piece.Color.rgb, float3(0.02, 0.02, 0.025), started * 0.85);
	surface.Metallic = 0.0;
	surface.PerceptualRoughness = 0.6;
	surface.Occlusion = 1.0;
	surface.Emissive = piece.Glow.rgb * (cracks * 5.0 + seams * 2.0 + hot * 3.0 + (inner ? 1.2 * started : 0.0)) +
		pale * (hot * seams * 9.0 + cracks * cracks * 4.0);
	surface.Alpha = 1.0;
	surface.Discard = false;
	surface.Thin = false;

	const ForwardLighting lit = ForwardLightSurface(view, Grid[0], surface, input.World, input.Position.xy);
	return ForwardOpaqueWrite(lit, surface, ForwardNoObject, input.CurrentClip, input.PreviousClip);
}

#endif
