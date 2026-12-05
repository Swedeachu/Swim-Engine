// Thick liquid in the opaque pass (Engine::GelSurfaces, which has the same layouts): blobs
// that run together, and with GEL_SHEETS the coat they leave on flat faces. Views through
// portals draw both, so everything that depends on the view comes from Views[0].
#include "Resources/DrawIndex.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct GelConstants
{
	float4 Colors[3];
	float Time;
	uint Openings;
	float CellSize;
	float Coat; // The amount, 0..1, from which a cell counts as coated.
};

[[vk::push_constant]] ConstantBuffer<GelConstants> Constants;

static const uint QuadCorner[6] = { 0, 1, 2, 0, 2, 3 };

// The corner of a quad, -1..1.
float2 GelCorner(uint vertexId)
{
	const uint corner = QuadCorner[vertexId % 6u];
	return float2(corner == 1u || corner == 2u ? 1.0 : -1.0, corner >= 2u ? 1.0 : -1.0);
}

StandardPbrSurface GelSurface(float3 color, float3 normal)
{
	StandardPbrSurface surface;
	surface.Normal = normal;
	surface.BaseColor = color;
	surface.Metallic = 0.0;
	surface.PerceptualRoughness = 0.14;
	surface.Occlusion = 1.0;
	// Light scatters inside it, so its shaded side keeps its colour.
	surface.Emissive = color * 0.12;
	surface.Alpha = 1.0;
	surface.Discard = false;
	surface.Thin = false;
	return surface;
}

#ifndef GEL_SHEETS

struct BlobRecord
{
	float4 Place;  // w: radius.
	float4 Before; // w: kind.
	uint4 Near0;
	uint4 Near1;
	float4 Inverse[3]; // Undoes its stretch. w: ripples (metres), their phase, and how much further it reaches.
};

[[vk::binding(0, 2)]] StructuredBuffer<BlobRecord> Blobs;

static const uint NoBlob = 0xffffffffu;
static const float Reach = 2.0;			// How far a blob is felt, of its radius.
static const float Threshold = 0.421875; // What one blob adds at its radius: (1 - 1 / Reach^2)^3.
static const int Steps = 24;
static const float RipplesAcross = 2.6; // Their number, over its radius.

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 World : GEL_WORLD;
	nointerpolation uint Index : GEL_INDEX;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const float2 corner = GelCorner(vertexId);
	VertexOutput output;
	output.Index = vertexId / 6u;
	const BlobRecord blob = Blobs[output.Index];
	const float3 offset = Views[0].CameraPosition - blob.Place.xyz;
	const float away = max(length(offset), 1.0e-4);
	const float bound = blob.Place.w * Reach * blob.Inverse[2].w;
	const float3 toCamera = offset / away;
	const float3 right = normalize(cross(abs(toCamera.y) > 0.99 ? float3(1, 0, 0) : float3(0, 1, 0), toCamera));
	const float3 up = cross(toCamera, right);
	// What the bound covers from here, in the plane through its middle.
	const float size = away > bound * 1.1 ? bound * away / sqrt(away * away - bound * bound) : 0.0;
	output.World = blob.Place.xyz + (right * corner.x + up * corner.y) * size;
	output.Position = ForwardProjectWorld(output.World, output.World).Position;
	return output;
}

struct Blend
{
	float Amount;
	float3 Slope; // Outward: where the amount falls.
	float3 Color;
	float3 Motion;
};

void AddBlob(inout Blend blend, uint index, float3 p)
{
	if (index == NoBlob)
	{
		return;
	}
	const BlobRecord blob = Blobs[index];
	const float bound = blob.Place.w * Reach;
	const float3 offset = p - blob.Place.xyz;
	const float far = bound * blob.Inverse[2].w;
	if (dot(offset, offset) > far * far)
	{
		return;
	}
	// Where this would be on a round one.
	const float ripple = blob.Inverse[0].w;
	const float waves = RipplesAcross / blob.Place.w;
	const float3 turns = offset.yzx * waves + blob.Inverse[1].w * float3(1.0, -1.0, 1.0) + float3(0.0, 2.1, 4.2);
	const float3 bent = offset + sin(turns) * ripple;
	const float3 round = float3(dot(blob.Inverse[0].xyz, bent), dot(blob.Inverse[1].xyz, bent), dot(blob.Inverse[2].xyz, bent));
	const float x = 1.0 - dot(round, round) / (bound * bound);
	if (x > 0.0)
	{
		const float amount = x * x * x;
		blend.Amount += amount;
		// The matrix is symmetric, so it is also its own transpose.
		const float3 back = float3(dot(blob.Inverse[0].xyz, round), dot(blob.Inverse[1].xyz, round), dot(blob.Inverse[2].xyz, round));
		const float3 swing = cos(turns) * (ripple * waves);
		const float3 outward = back + float3(back.z * swing.z, back.x * swing.x, back.y * swing.y);
		blend.Slope += outward * (6.0 * x * x / (bound * bound));
		blend.Color += Constants.Colors[min(uint(blob.Before.w + 0.5), 2u)].rgb * amount;
		blend.Motion += (blob.Before.xyz - blob.Place.xyz) * amount;
	}
}

Blend BlendAt(uint index, float3 p)
{
	Blend blend;
	blend.Amount = 0.0;
	blend.Slope = float3(0.0, 0.0, 0.0);
	blend.Color = float3(0.0, 0.0, 0.0);
	blend.Motion = float3(0.0, 0.0, 0.0);
	const BlobRecord blob = Blobs[index];
	// Itself, then its neighbours in the order Near0[0], Near1[0], Near0[1]... One loop, so the
	// buffer is read at one place (GPU-assisted validation instruments every read site).
	[loop]
	for (uint k = 0u; k < 9u; ++k)
	{
		const uint other = k == 0u ? index : (k & 1u) != 0u ? blob.Near0[(k - 1u) >> 1u] : blob.Near1[(k - 2u) >> 1u];
		AddBlob(blend, other, p);
	}
	return blend;
}

// ForwardOpaqueTargets with the depth of the traced surface.
struct BlobOutput
{
	float4 Color : SV_Target0;
	float ObjectId : SV_Target1;
	float2 Velocity : SV_Target2;
	float4 Normal : SV_Target3;
	float4 Indirect : SV_Target4;
	float4 Reflectance : SV_Target5;
	float4 Specular : SV_Target6;
	float Depth : SV_Depth;
};

[shader("fragment")]
BlobOutput fragmentMain(VertexOutput input)
{
	const ForwardView view = Views[0];
	const BlobRecord blob = Blobs[input.Index];
	const float3 eye = view.CameraPosition;
	const float3 ray = normalize(input.World - eye);
	const float bound = blob.Place.w * Reach * blob.Inverse[2].w;
	const float3 offset = eye - blob.Place.xyz;
	const float b = dot(offset, ray);
	const float inside = b * b - dot(offset, offset) + bound * bound;
	if (inside <= 0.0)
	{
		discard;
	}
	const float root = sqrt(max(inside, 0.0));
	const float first = max(-b - root, 0.0);
	const float stride = (-b + root - first) / float(Steps);

	// March in even steps to the first sample inside, halve the last step six times, then blend
	// at the surface. One loop with one BlendAt, so the blob buffer is read at few places.
	float low = first;
	float high = -1.0;
	int halvings = 0;
	float t = first + stride;
	Blend blend;
	blend.Amount = 0.0;
	blend.Slope = float3(0.0, 0.0, 0.0);
	blend.Color = float3(0.0, 0.0, 0.0);
	blend.Motion = float3(0.0, 0.0, 0.0);
	[loop]
	for (int i = 0; i < Steps + 7; ++i)
	{
		blend = BlendAt(input.Index, eye + ray * t);
		if (halvings == 6)
		{
			break; // blend is the surface, at high.
		}
		const bool hit = blend.Amount > Threshold;
		if (high < 0.0)
		{
			if (!hit)
			{
				if (i + 1 >= Steps)
				{
					discard;
				}
				low = t;
				t = first + stride * float(i + 2);
				continue;
			}
			high = t;
		}
		else
		{
			if (hit)
			{
				high = t;
			}
			else
			{
				low = t;
			}
			++halvings;
		}
		t = halvings < 6 ? (low + high) * 0.5 : high;
	}

	const float3 world = eye + ray * high;
	const ForwardClip clip = ForwardProjectWorld(world, world + blend.Motion / max(blend.Amount, 1.0e-4));
	// Nearer than the near plane (the plane of the portal, in a view through one).
	if (clip.Position.w <= 0.0 || clip.Position.z > clip.Position.w)
	{
		discard;
	}
	const float3 color = blend.Color / max(blend.Amount, 1.0e-4);
	const float3 normal = normalize(blend.Slope + float3(0.0, 1.0e-6, 0.0));
	const StandardPbrSurface surface = GelSurface(color, normal);
	const ForwardLighting lit = ForwardLightSurface(view, Grid[0], surface, world, input.Position.xy);
	const ForwardOpaqueTargets targets = ForwardOpaqueWrite(lit, surface, ForwardNoObject, clip.Current, clip.Previous);
	BlobOutput output;
	output.Color = targets.Color;
	output.ObjectId = targets.ObjectId;
	output.Velocity = targets.Velocity;
	output.Normal = targets.Normal;
	output.Indirect = targets.Indirect;
	output.Reflectance = targets.Reflectance;
	output.Specular = targets.Specular;
	output.Depth = saturate(clip.Position.z / clip.Position.w);
	return output;
}

#else

struct SheetRecord
{
	float4 Origin; // w: columns.
	float4 Right;  // w: rows.
	float4 Up;	   // w: its first cell.
	float4 Normal;
	float4 Bounds; // From x, y to x, y, in metres.
};

[[vk::binding(0, 2)]] StructuredBuffer<SheetRecord> Sheets;
[[vk::binding(1, 2)]] StructuredBuffer<uint> Cells;		 // Four cells each: amount * 4 + kind + 1, or zero.
[[vk::binding(2, 2)]] StructuredBuffer<float4> Openings; // Centre, right, up of each.

static const float SheetOffset = 0.006;
static const float Thickness = 0.035;

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 World : GEL_WORLD;
	float2 Place : GEL_PLACE; // Metres from its first corner.
	nointerpolation uint Index : GEL_INDEX;
	float4 CurrentClip : CURRENT_CLIP;
	float4 PreviousClip : PREVIOUS_CLIP;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const float2 corner = GelCorner(vertexId) * 0.5 + 0.5;
	VertexOutput output;
	output.Index = vertexId / 6u;
	const SheetRecord sheet = Sheets[output.Index];
	output.Place = lerp(sheet.Bounds.xy, sheet.Bounds.zw, corner);
	output.World = sheet.Origin.xyz + sheet.Right.xyz * output.Place.x + sheet.Up.xyz * output.Place.y + sheet.Normal.xyz * SheetOffset;
	const ForwardClip clip = ForwardProjectWorld(output.World, output.World);
	output.Position = clip.Position;
	output.CurrentClip = clip.Current;
	output.PreviousClip = clip.Previous;
	return output;
}

float GelHash(float2 p)
{
	const float3 q = frac(float3(p.xyx) * 0.1031);
	const float3 r = q + dot(q, q.yzx + 33.33);
	return frac((r.x + r.y) * r.z);
}

float GelNoise(float2 p)
{
	const float2 cell = floor(p);
	const float2 f = frac(p);
	const float2 u = f * f * (3.0 - 2.0 * f);
	return lerp(lerp(GelHash(cell), GelHash(cell + float2(1, 0)), u.x),
		lerp(GelHash(cell + float2(0, 1)), GelHash(cell + float2(1, 1)), u.x), u.y);
}

// x: noise; yz: its slope per metre.
float3 GelWaves(float2 p, float scale)
{
	const float apart = 0.06 / scale;
	const float here = GelNoise(p * scale);
	const float right = GelNoise((p + float2(apart, 0.0)) * scale);
	const float up = GelNoise((p + float2(0.0, apart)) * scale);
	return float3(here, (right - here) / apart, (up - here) / apart);
}

[shader("fragment")]
ForwardOpaqueTargets fragmentMain(VertexOutput input)
{
	const ForwardView view = Views[0];
	const SheetRecord sheet = Sheets[input.Index];
	const int2 size = int2(int(sheet.Origin.w + 0.5), int(sheet.Right.w + 0.5));
	const uint firstCell = uint(sheet.Up.w + 0.5);

	// Three by three cells under a smooth curve, and the slope of that.
	const float2 scaled = input.Place / Constants.CellSize;
	const int2 middle = int2(floor(scaled));
	const float2 f = scaled - float2(middle) - 0.5;
	const float3 weightX = float3(0.5 * (0.5 - f.x) * (0.5 - f.x), 0.75 - f.x * f.x, 0.5 * (0.5 + f.x) * (0.5 + f.x));
	const float3 weightY = float3(0.5 * (0.5 - f.y) * (0.5 - f.y), 0.75 - f.y * f.y, 0.5 * (0.5 + f.y) * (0.5 + f.y));
	const float3 slopeX = float3(f.x - 0.5, -2.0 * f.x, 0.5 + f.x);
	const float3 slopeY = float3(f.y - 0.5, -2.0 * f.y, 0.5 + f.y);
	float3 amounts = float3(0.0, 0.0, 0.0);
	float2 slope = float2(0.0, 0.0);
	for (int y = 0; y < 3; ++y)
	{
		for (int x = 0; x < 3; ++x)
		{
			const int2 cell = clamp(middle + int2(x - 1, y - 1), int2(0, 0), size - 1);
			const uint at = firstCell + uint(cell.y * size.x + cell.x);
			const uint packedCell = (Cells[at >> 2u] >> ((at & 3u) * 8u)) & 255u;
			const uint kind = packedCell & 3u;
			if (kind > 0u)
			{
				const float amount = float(packedCell >> 2u) / 63.0;
				amounts[kind - 1u] += amount * weightX[x] * weightY[y];
				slope += float2(slopeX[x] * weightY[y], weightX[x] * slopeY[y]) * (amount / Constants.CellSize);
			}
		}
	}

	const float3 edgeNoise = GelWaves(input.Place + sheet.Normal.xy * 17.0, 3.1);
	const float total = amounts.x + amounts.y + amounts.z;
	const float level = total + (edgeNoise.x - 0.5) * 0.24 * saturate(total * 6.0);
	if (level < Constants.Coat)
	{
		discard;
	}
	for (uint i = 0u; i < Constants.Openings; ++i)
	{
		const float3 right = Openings[i * 3u + 1u].xyz;
		const float3 up = Openings[i * 3u + 2u].xyz;
		const float3 offset = input.World - Openings[i * 3u].xyz;
		const float2 p = float2(dot(offset, right) / dot(right, right), dot(offset, up) / dot(up, up));
		if (dot(p, p) < 1.0 && abs(dot(offset, normalize(cross(right, up)))) < 0.15)
		{
			discard;
		}
	}

	// Round at its edges, then flat with slow waves in it.
	const float height = saturate((level - Constants.Coat) / 0.28);
	const float steep = 2.0 * (1.0 - height) / 0.28;
	const float2 edge = (slope + edgeNoise.yz * 0.24) * (steep * Thickness);
	const float3 swell = GelWaves(input.Place + float2(Constants.Time * 0.05, -Constants.Time * 0.035), 1.7);
	const float3 ripple = GelWaves(input.Place - float2(Constants.Time * 0.03, Constants.Time * 0.02), 6.5);
	const float2 waves = (swell.yz * 0.05 + ripple.yz * 0.008) * height;
	const float2 tilt = clamp(edge + waves, -1.6, 1.6);
	const float3 normal = normalize(sheet.Normal.xyz - sheet.Right.xyz * tilt.x - sheet.Up.xyz * tilt.y);

	// Where two kinds meet, one gives way to the other quickly.
	const float3 squared = amounts * amounts;
	const float3 share = squared * squared + 1.0e-6;
	const float3 color = (Constants.Colors[0].rgb * share.x + Constants.Colors[1].rgb * share.y + Constants.Colors[2].rgb * share.z) /
		(share.x + share.y + share.z);
	const StandardPbrSurface surface = GelSurface(color * lerp(0.6, 1.0, height) * (0.92 + 0.16 * swell.x), normal);
	const ForwardLighting lit = ForwardLightSurface(view, Grid[0], surface, input.World, input.Position.xy);
	return ForwardOpaqueWrite(lit, surface, ForwardNoObject, input.CurrentClip, input.PreviousClip);
}

#endif
