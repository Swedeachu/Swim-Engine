// A portal's opening (FrameRendererPortals.cpp), drawn in the Forward+ opaque pass: the view
// through it, sampled where this pixel is on screen, inside a glowing rim that bends what is
// behind it. The pixel's point on the portal's plane is solved from its screen position, so
// the same shader covers an opening with its quad or, when the eye is so close that the near
// plane would cut the quad, with a fullscreen triangle.

#include "Resources/DrawIndex.slang"
#include "ForwardPlus/ForwardFrame.slang"

struct PortalRecord
{
	float3 Position;
	float Open;
	float3 Right;
	float HalfWidth;
	float3 Up;
	float HalfHeight;
	float3 Normal;
	float HasView;
	float3 Color;
	float Ripple;
	float3 Accent;
	float Time;
	float2 Viewport;
	float2 Reserved;
};

struct PortalConstants
{
	uint Index;
	uint Fullscreen;
	uint Count; // Of the records.
	uint Reserved;
};

[[vk::binding(0, 2)]] StructuredBuffer<PortalRecord> Portals;
[[vk::binding(1, 2)]] Texture2D<float4> PortalScene;
[[vk::binding(2, 2)]] Texture2D<float4> PortalVelocity;
[[vk::binding(3, 2)]] SamplerState PortalSampler;
[[vk::push_constant]] ConstantBuffer<PortalConstants> Constants;

static const float RimOutside = 0.26;	// Metres the glow reaches past the opening.
static const float RimInside = 0.055;
static const float SurfaceOffset = 0.004; // Metres in front of the surface.

float Hash(float2 p)
{
	const float3 q = frac(float3(p.xyx) * 0.1031);
	const float3 r = q + dot(q, q.yzx + 33.33);
	return frac((r.x + r.y) * r.z);
}

float Noise(float2 p)
{
	const float2 cell = floor(p);
	const float2 f = frac(p);
	const float2 u = f * f * (3.0 - 2.0 * f);
	const float bottom = lerp(Hash(cell), Hash(cell + float2(1, 0)), u.x);
	const float top = lerp(Hash(cell + float2(0, 1)), Hash(cell + float2(1, 1)), u.x);
	return lerp(bottom, top, u.y);
}

float Turbulence(float2 p)
{
	return Noise(p) * 0.55 + Noise(p * 2.07 + 11.3) * 0.3 + Noise(p * 4.21 + 3.7) * 0.15;
}

// About how many metres outside the oval (negative inside).
float Outline(float2 p, float2 size)
{
	const float scaled = length(p / size);
	const float slope = length(p / (size * size));
	return slope > 1.0e-4 ? scaled * (scaled - 1.0) / slope : -min(size.x, size.y);
}

// Whether another opening in the same plane is nearer to this point on it. Where the glows
// of two side by side would overlap, at one depth, each keeps to its own side.
bool BelongsToAnother(PortalRecord portal, float2 p, float outline)
{
	const float3 world = portal.Position + portal.Right * p.x + portal.Up * p.y;
	for (uint i = 0; i < Constants.Count; ++i)
	{
		const PortalRecord other = Portals[i];
		const float3 offset = world - other.Position;
		if (i == Constants.Index || dot(other.Normal, portal.Normal) < 0.999 || abs(dot(offset, portal.Normal)) > 0.02)
		{
			continue;
		}
		const float away = Outline(float2(dot(offset, other.Right), dot(offset, other.Up)), float2(other.HalfWidth, other.HalfHeight));
		if (away < outline || (away == outline && i < Constants.Index))
		{
			return true;
		}
	}
	return false;
}

// Noise along the rim without a seam where the angle wraps around.
float RimNoise(float2 around, float scale, float2 offset)
{
	return Turbulence(around * scale + offset);
}

// Uv is unused: an entry-point input of system values alone has no varying layout, which
// the runtime shader interface rejects.
struct VertexOutput
{
	float4 Position : SV_Position;
	float2 Uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	VertexOutput output;
	if (Constants.Fullscreen != 0)
	{
		const float2 corner = float2(float((vertexId << 1) & 2u), float(vertexId & 2u));
		output.Position = float4(corner * 2.0 - 1.0, 0.5, 1.0);
		output.Uv = corner;
		return output;
	}
	const PortalRecord portal = Portals[Constants.Index];
	const float2 quad[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
	const float2 corner = quad[vertexId] * (float2(portal.HalfWidth, portal.HalfHeight) + RimOutside);
	const float3 world = portal.Position + portal.Right * corner.x + portal.Up * corner.y + portal.Normal * SurfaceOffset;
	output.Position = ForwardProjectWorld(world, world).Position;
	output.Uv = quad[vertexId];
	return output;
}

// ForwardOpaqueTargets with the depth of the portal's plane.
struct PortalOutput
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

float4 Project(float4 p)
{
	return float4(dot(Views[0].ViewProjection[0], p), dot(Views[0].ViewProjection[1], p), dot(Views[0].ViewProjection[2], p),
		dot(Views[0].ViewProjection[3], p));
}

[shader("fragment")]
PortalOutput fragmentMain(VertexOutput input)
{
	const PortalRecord portal = Portals[Constants.Index];
	const float2 size = float2(portal.HalfWidth, portal.HalfHeight);
	const float2 screen = (input.Position.xy + input.Uv * 0.0) / portal.Viewport;
	const float2 ndc = float2(screen.x * 2.0 - 1.0, 1.0 - screen.y * 2.0) - Views[0].JitterOverlay.xy;

	// The plane point p = (x, y) whose projection is this pixel: a 2x2 system, no inverse matrix.
	const float4 origin = Project(float4(portal.Position + portal.Normal * SurfaceOffset, 1.0));
	const float4 alongX = Project(float4(portal.Right, 0.0));
	const float4 alongY = Project(float4(portal.Up, 0.0));
	const float2 columnX = alongX.xy - ndc * alongX.w;
	const float2 columnY = alongY.xy - ndc * alongY.w;
	const float2 target = ndc * origin.w - origin.xy;
	const float determinant = columnX.x * columnY.y - columnX.y * columnY.x;
	const float2 p = float2(target.x * columnY.y - target.y * columnY.x, columnX.x * target.y - columnX.y * target.x) /
		(abs(determinant) < 1.0e-12 ? 1.0e-12 : determinant);
	const float4 clip = origin + alongX * p.x + alongY * p.y;
	if (clip.w <= 0.0)
	{
		discard;
	}

	const float time = portal.Time;
	const float angle = atan2(p.y / size.y, p.x / size.x);
	const float2 around = normalize(p / size + float2(1.0e-5, 0.0));
	const float outline = Outline(p, size);
	if (outline > 0.0 && BelongsToAnother(portal, p, outline))
	{
		discard;
	}
	// Opening: a lens that unfolds from the centre, twisting as it settles.
	const float closed = 1.0 - portal.Open;
	const float petals = 1.0 + 0.4 * cos(angle * 3.0 + closed * 11.0) * portal.Open;
	// Passing through sends rings outward, and the rim shimmers.
	const float ring = sin(length(p / size) * 16.0 - time * 14.0) * portal.Ripple;
	const float flow = RimNoise(around, 2.6, float2(time * 0.35, outline * 7.0 - time * 0.9));
	const float edge = outline + closed * min(size.x, size.y) * 1.05 * petals + ring * 0.012;
	// Wisps: thin tongues that lean over as they lift off the rim and tear away.
	const float lean = edge * 5.0 - time * 0.55;
	const float2 leaning = float2(around.x * cos(lean) - around.y * sin(lean), around.x * sin(lean) + around.y * cos(lean));
	const float wisps = pow(saturate(RimNoise(leaning, 5.5, float2(time * 0.2, -time * 0.7 + edge * 9.0)) * 1.25), 3.0);
	const float reach = wisps * (0.13 + 0.07 * portal.Ripple + 0.12 * closed);
	const float glow = edge - (flow - 0.5) * 0.06 - reach;

	// The glow thins out past the opening; the dither turns into a smooth falloff under TAA.
	const float coverage = (1.0 - smoothstep(0.012, 0.085, glow)) * saturate((RimOutside - edge) * 12.0);
	const float dither = frac(52.9829189 * frac(dot(input.Position.xy, float2(0.06711056, 0.00583715))) + frac(time * 37.0));
	if (edge > 0.0 && coverage <= dither)
	{
		discard;
	}

	const float inside = saturate(-edge / RimInside);
	const float3 filament = lerp(portal.Color, portal.Accent, smoothstep(0.35, 0.8, flow));
	const float core = exp(-abs(edge - (flow - 0.5) * 0.03) * 52.0);
	const float strands = pow(saturate(RimNoise(around, 6.0, float2(-time * 0.8, time * 0.6 + outline * 22.0))), 3.0);
	// Two bright arcs chase each other round the rim, with a longer tail behind each.
	const float chase = frac((angle / 6.2831853 - time * 0.11) * 2.0);
	const float arcs = pow(chase, 7.0) * exp(-abs(edge) * 24.0);
	// Pale right at the edge, its own colour further out, and fading along the wisps.
	const float3 hot = lerp(filament, float3(1.0, 1.0, 1.0), saturate(core * 0.35 + arcs * 0.4));
	const float3 rim = hot * (0.9 + core * 9.0 + strands * 5.0 + arcs * 13.0 + portal.Ripple * 4.0 + closed * 5.0) *
		exp(-max(edge, 0.0) * 7.0);

	float3 color;
	float2 velocity = float2(0.0, 0.0);
	if (portal.HasView > 0.5)
	{
		// Space bends near the edge: sample a little further in, as if through a lens.
		const float bendWidth = 0.22;
		const float bend = pow(saturate(1.0 + edge / bendWidth), 2.0);
		const float2 inward = -p / max(length(p), 1.0e-3);
		const float2 bent = p + inward * (bend * (0.07 + 0.03 * flow) + ring * 0.03);
		const float4 bentClip = origin + alongX * bent.x + alongY * bent.y;
		float2 uv = screen;
		if (bentClip.w > 0.01)
		{
			const float2 shift = (bentClip.xy / bentClip.w - clip.xy / clip.w) * float2(0.5, -0.5);
			uv = saturate(screen + clamp(shift, -0.05, 0.05));
		}
		color = PortalScene.SampleLevel(PortalSampler, uv, 0.0).rgb;
		velocity = PortalVelocity.SampleLevel(PortalSampler, uv, 0.0).xy;
		color += portal.Color * (bend * bend * 0.35 + max(ring, 0.0) * 0.25 + arcs * 0.5);
	}
	else
	{
		// No link (or too many portals deep): a slow whirl in the portal's own colours.
		const float radius = length(p / size);
		const float twist = angle + radius * 3.5 - time * 0.45;
		const float cloud = Turbulence(float2(cos(twist), sin(twist)) * (1.2 + radius * 2.4) + time * 0.12);
		const float spark = pow(saturate(Turbulence(float2(cos(twist * 2.0), sin(twist)) * 5.0 - time * 0.3)), 6.0);
		color = lerp(portal.Color * 0.05, portal.Accent * 0.5, smoothstep(0.3, 0.85, cloud)) + portal.Color * (spark * 2.0);
		color *= 0.35 + radius * 0.9;
		// Its own plane's motion.
		const float3 world = portal.Position + portal.Normal * SurfaceOffset + portal.Right * p.x + portal.Up * p.y;
		const ForwardClip motion = ForwardProjectWorld(world, world);
		if (motion.Previous.w > 0.0)
		{
			velocity = (motion.Current.xy / motion.Current.w - motion.Previous.xy / motion.Previous.w) * float2(0.5, -0.5);
		}
	}
	// The rim takes over toward the edge.
	color = lerp(rim, color, smoothstep(0.0, 1.0, inside));

	PortalOutput output;
	output.Color = float4(min(color, 64.0), 1.0);
	output.ObjectId = 0.0;
	output.Velocity = velocity;
	output.Normal = float4(portal.Normal, 1.0);
	// No indirect light or reflectance: ambient occlusion and reflections, which would use
	// this plane's depth, leave the view through the opening alone.
	output.Indirect = float4(0.0, 0.0, 0.0, 1.0);
	output.Reflectance = float4(0.0, 0.0, 0.0, 1.0);
	output.Specular = float4(0.0, 0.0, 0.0, 1.0);
	// Reverse-Z; a point nearer than the near plane still covers what is behind it.
	output.Depth = saturate(clip.z / clip.w);
	return output;
}
