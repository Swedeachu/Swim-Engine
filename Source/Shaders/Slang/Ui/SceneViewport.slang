// Offscreen scene viewports for UI (SceneViewports): meshes pulled as StandardVertex from
// one GeometryHeap vertex page, one record per draw (gl_InstanceIndex = firstInstance),
// a directional light plus ambient, alpha-masked base colour through the bindless table.
// Mode 1 draws a full-viewport triangle at the far plane in ClearColor (the region clear).
// Output is premultiplied linear (the target encodes sRGB in hardware). Translucent draws
// (Flags bit 1, blended over) keep their alpha and only the faces turned towards LocalEye.
// Flat draws (Flags bit 2, clay previews) light one normal per face from the derivatives.
// Mode 2 draws overlay records (SceneOverlay): screen-space lines and points expanded from
// clip-space ends to their pixel size, and filled triangles; six vertices per record from
// firstInstance. OutputFlags bit 0 encodes sRGB in the shader (UNORM targets).

#include "Resources/DrawIndex.slang"

struct SceneViewportDraw
{
	float4 ClipFromLocal[4];
	float4 NormalFromLocal[3];
	float4 Tint;
	float4 LocalEye; // Eye position (w 1) or direction towards it (w 0), in the mesh's space.
	uint Texture;
	uint Sampler;
	float AlphaCutoff;
	uint Flags; // Bit 0 lit, bit 1 translucent.
};

struct SceneViewportConstants
{
	float4 LightDirection; // Towards the light, normalized.
	float4 LightColor;
	float4 Ambient;
	float4 ClearColor;
	uint Mode;
	float ViewWidth; // Mode 2: the region's size in pixels.
	float ViewHeight;
	uint OutputFlags;
};

struct OverlayRecord
{
	float4 Clip[3];
	float4 Color; // Linear, straight alpha.
	float Size;	  // Line width or point size in pixels.
	uint Kind;	  // 0 line, 1 point, 2 triangle.
	uint Shape;	  // Points: 0 circle, 1 square, 2 diamond.
	float Reserved;
};

[[vk::binding(0, 0)]] StructuredBuffer<SceneViewportDraw> Draws;
[[vk::binding(1, 0)]] StructuredBuffer<float> Vertices;
[[vk::binding(2, 0)]] StructuredBuffer<OverlayRecord> Overlays;
[[vk::binding(0, 1)]] SamplerState Samplers[];
[[vk::binding(1, 1)]] Texture2D<float4> Textures[];
[[vk::push_constant]] ConstantBuffer<SceneViewportConstants> Constants;

static const uint VertexFloats = 12;

struct VertexOutput
{
	float4 Position : SV_Position;
	float3 Normal : NORMAL;
	float2 Uv : TEXCOORD0;
	nointerpolation uint Draw : TEXCOORD1;
	float3 LocalPosition : TEXCOORD2;
	float3 LocalNormal : TEXCOORD3;
	float4 OverlayColor : TEXCOORD4;
	float3 OverlayLocal : TEXCOORD5; // Pixels from the line's centre or point (xy), half size (z).
	nointerpolation uint OverlayKind : TEXCOORD6;
};

float3 OverlayLinearToSrgb(float3 c)
{
	c = saturate(c);
	return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

VertexOutput OverlayVertex(uint vertexId, uint firstRecord)
{
	VertexOutput output;
	output.Normal = float3(0, 0, 1);
	output.Uv = float2(0, 0);
	output.Draw = 0;
	output.LocalPosition = float3(0, 0, 0);
	output.LocalNormal = float3(0, 0, 1);
	const OverlayRecord record = Overlays[firstRecord + vertexId / 6];
	const uint corner = vertexId % 6;
	const float2 pixels = max(float2(Constants.ViewWidth, Constants.ViewHeight), float2(1, 1));
	output.OverlayColor = record.Color;
	output.OverlayKind = record.Kind | (record.Shape << 4);
	output.OverlayLocal = float3(0, 0, 1.0e6);

	if (record.Kind == 2)
	{
		output.Position = record.Clip[corner < 3 ? corner : 0];
		return output;
	}

	// Quad corners: 0 (-,-), 1 (+,-), 2 (+,+), 3 (-,-), 4 (+,+), 5 (-,+); x runs along a line.
	const float along = (corner == 1 || corner == 2 || corner == 4) ? 1.0 : -1.0;
	const float across = (corner == 2 || corner == 4 || corner == 5) ? 1.0 : -1.0;
	const float halfSize = record.Size * 0.5 + 1.0; // One pixel of antialiasing margin.

	if (record.Kind == 0)
	{
		const float4 a = record.Clip[0];
		const float4 b = record.Clip[1];
		const float2 na = a.xy / a.w;
		const float2 nb = b.xy / b.w;
		const float2 delta = (nb - na) * pixels * 0.5;
		const float span = sqrt(dot(delta, delta));
		const float2 direction = span > 1.0e-3 ? delta / span : float2(1, 0);
		const float2 normal = float2(-direction.y, direction.x);
		const float4 end = along > 0.0 ? b : a;
		const float2 offset = normal * across * halfSize;
		output.Position = float4(end.xy / end.w + offset * 2.0 / pixels, end.z / end.w, 1.0);
		output.OverlayLocal = float3(0.0, across * halfSize, record.Size * 0.5);
		return output;
	}

	const float4 c = record.Clip[0];
	const float2 offset = float2(along, across) * halfSize;
	output.Position = float4(c.xy / c.w + offset * 2.0 / pixels, c.z / c.w, 1.0);
	output.OverlayLocal = float3(offset, record.Size * 0.5);
	return output;
}

[shader("vertex")]
VertexOutput vertexMain(uint vertexIdInput : SWIM_VERTEX_INDEX, uint instanceIdInput : SWIM_INSTANCE_INDEX SWIM_DRAW_BASE_PARAMETERS)
{
	const uint vertexId = DrawVertexIndex(vertexIdInput);
	const uint instanceId = DrawInstanceIndex(instanceIdInput);
	if (Constants.Mode == 2)
	{
		return OverlayVertex(vertexId, instanceId);
	}

	VertexOutput output;
	output.OverlayColor = float4(0, 0, 0, 0);
	output.OverlayLocal = float3(0, 0, 0);
	output.OverlayKind = 0;
	if (Constants.Mode == 1)
	{
		const float2 corner = float2(float((vertexId << 1) & 2), float(vertexId & 2));
		output.Position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
		output.Normal = float3(0, 0, 1);
		output.Uv = float2(0, 0);
		output.Draw = 0;
		output.LocalPosition = float3(0, 0, 0);
		output.LocalNormal = float3(0, 0, 1);
		return output;
	}

	const SceneViewportDraw draw = Draws[instanceId];
	const uint base = vertexId * VertexFloats;
	const float4 p = float4(Vertices[base], Vertices[base + 1], Vertices[base + 2], 1.0);
	const float3 n = float3(Vertices[base + 3], Vertices[base + 4], Vertices[base + 5]);
	output.Position = float4(dot(draw.ClipFromLocal[0], p), dot(draw.ClipFromLocal[1], p), dot(draw.ClipFromLocal[2], p),
		dot(draw.ClipFromLocal[3], p));
	output.Normal = float3(dot(draw.NormalFromLocal[0].xyz, n), dot(draw.NormalFromLocal[1].xyz, n), dot(draw.NormalFromLocal[2].xyz, n));
	output.Uv = float2(Vertices[base + 10], Vertices[base + 11]);
	output.Draw = instanceId;
	output.LocalPosition = p.xyz;
	output.LocalNormal = n;
	return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target0
{
	if (Constants.Mode == 1)
	{
		return Constants.ClearColor;
	}

	if (Constants.Mode == 2)
	{
		const uint kind = input.OverlayKind & 15u;
		const uint shape = input.OverlayKind >> 4;
		float distance = 0.0;

		if (kind == 0)
		{
			distance = abs(input.OverlayLocal.y);
		}
		else if (kind == 1)
		{
			const float2 p = abs(input.OverlayLocal.xy);
			distance = shape == 1 ? max(p.x, p.y) : shape == 2 ? (p.x + p.y) * 0.70710678 : sqrt(dot(p, p));
		}

		const float coverage = kind == 2 ? 1.0 : saturate(input.OverlayLocal.z + 0.5 - distance);
		const float alpha = saturate(input.OverlayColor.a) * coverage;
		if (alpha <= 0.0)
		{
			discard;
		}

		const float3 color = (Constants.OutputFlags & 1u) != 0 ? OverlayLinearToSrgb(input.OverlayColor.rgb) : input.OverlayColor.rgb;
		return float4(color * alpha, alpha);
	}

	const SceneViewportDraw draw = Draws[input.Draw];
	const float4 texel = Textures[NonUniformResourceIndex(draw.Texture)].Sample(Samplers[NonUniformResourceIndex(draw.Sampler)], input.Uv);
	const float4 color = texel * draw.Tint;
	if (color.a < draw.AlphaCutoff)
	{
		discard;
	}

	const bool translucent = (draw.Flags & 2u) != 0;
	if (translucent && dot(input.LocalNormal, draw.LocalEye.xyz - input.LocalPosition * draw.LocalEye.w) <= 0.0)
	{
		discard;
	}

	float3 light = float3(1, 1, 1);
	if ((draw.Flags & 1u) != 0)
	{
		float3 n = normalize(input.Normal);
		if ((draw.Flags & 4u) != 0)
		{
			// Flat: the face's normal (towards the viewer: screen x runs right, y down).
			const float3 face = cross(ddy(input.LocalPosition), ddx(input.LocalPosition));
			const float3 world = float3(dot(draw.NormalFromLocal[0].xyz, face), dot(draw.NormalFromLocal[1].xyz, face),
				dot(draw.NormalFromLocal[2].xyz, face));
			n = dot(world, world) > 1.0e-20 ? normalize(world) : n;
		}
		light = Constants.Ambient.rgb + Constants.LightColor.rgb * saturate(dot(n, Constants.LightDirection.xyz));
	}

	if (translucent)
	{
		const float alpha = saturate(color.a);
		return float4(color.rgb * light * alpha, alpha);
	}

	return float4(color.rgb * light, 1.0);
}
