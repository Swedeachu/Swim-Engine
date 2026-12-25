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
// Studio draws (Flags bit 3, SceneViewports::DrawStudio) have a standard material and are lit by
// soft boxes that stand around the camera; OutputFlags bit 1 makes the clear a backdrop.

#include "Resources/DrawIndex.slang"
#include "Materials/StandardPbr.slang"
#include "Features/LandSurface.slang"
#include "Features/PaintSurface.slang"
#include "Features/WaterSurface.slang"

struct SceneViewportDraw
{
	float4 ClipFromLocal[4];
	float4 NormalFromLocal[3];
	float4 Tint;
	float4 LocalEye; // Eye position (w 1) or direction towards it (w 0), in the mesh's space.
	uint Texture;
	uint Sampler;
	float AlphaCutoff;
	uint Flags; // Bit 0 lit, bit 1 translucent, bit 2 flat, bit 3 studio, bit 4 mirrored.
};

struct SceneViewportStudioDraw
{
	float4 WorldFromLocal[3];
	float4 Material[7]; // StandardMaterialRows.
};

struct SceneViewportConstants
{
	float4 LightDirection; // Towards the light, normalized. Studio: the camera's right.
	float4 LightColor;	   // Studio: the eye (w 1), or the direction towards it (w 0).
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
[[vk::binding(3, 0)]] StructuredBuffer<SceneViewportStudioDraw> Studio;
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
	float3 WorldPosition : TEXCOORD7;
	float4 Tangent : TEXCOORD8;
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
	output.WorldPosition = float3(0, 0, 0);
	output.Tangent = float4(1, 0, 0, 1);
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
	output.WorldPosition = float3(0, 0, 0);
	output.Tangent = float4(1, 0, 0, 1);
	if (Constants.Mode == 1)
	{
		const float2 corner = float2(float((vertexId << 1) & 2), float(vertexId & 2));
		output.Position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
		output.Normal = float3(0, 0, 1);
		output.Uv = corner;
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
	if ((draw.Flags & 8u) != 0)
	{
		const SceneViewportStudioDraw studio = Studio[instanceId];
		const float3 t = float3(Vertices[base + 6], Vertices[base + 7], Vertices[base + 8]);
		output.WorldPosition = float3(dot(studio.WorldFromLocal[0], p), dot(studio.WorldFromLocal[1], p), dot(studio.WorldFromLocal[2], p));
		output.Tangent = float4(dot(studio.WorldFromLocal[0].xyz, t), dot(studio.WorldFromLocal[1].xyz, t), dot(studio.WorldFromLocal[2].xyz, t),
			(draw.Flags & 16u) != 0 ? -Vertices[base + 9] : Vertices[base + 9]);
	}
	return output;
}

// --- The studio: x is the camera's right, y up, z towards the camera ---------------------

// How much of a soft box one sees that way; the rougher the surface, the softer its edge.
float StudioBox(float3 way, float3 centre, float2 size, float blur)
{
	const float3 across = normalize(cross(float3(0, 1, 0), centre));
	const float3 along = cross(centre, across);
	const float ahead = dot(way, centre);
	const float2 at = abs(float2(dot(way, across), dot(way, along))) / max(ahead, 1.0e-3);
	const float2 inside = 1.0 - smoothstep(size - blur * 0.5, size + 0.03 + blur * 1.6, at);
	return ahead > 0.0 ? inside.x * inside.y / (1.0 + 2.2 * blur) : 0.0;
}

static const float3 StudioKey = float3(-0.5534, 0.6225, 0.5534);
static const float3 StudioFill = float3(0.7845, 0.1961, 0.5883);
static const float3 StudioRim = float3(0.6529, 0.4664, -0.5969);

float3 StudioRadiance(float3 way, float roughness)
{
	const float blur = roughness * roughness;
	const float3 room = lerp(float3(0.07, 0.072, 0.078), float3(0.5, 0.52, 0.56), smoothstep(-0.35 - blur * 0.6, 1.0 + blur * 0.4, way.y));
	return room + StudioBox(way, StudioKey, float2(0.42, 0.42), blur) * float3(5.4, 5.2, 4.9) +
		StudioBox(way, StudioFill, float2(0.22, 0.75), blur) * float3(1.1, 1.2, 1.35) +
		StudioBox(way, StudioRim, float2(0.3, 0.9), blur) * float3(3.2, 3.5, 4.0);
}

// What a matt white surface facing that way reflects.
float3 StudioIrradiance(float3 normal)
{
	const float3 room = lerp(float3(0.13, 0.13, 0.135), float3(0.42, 0.43, 0.45), normal.y * 0.5 + 0.5);
	const float key = saturate((dot(normal, StudioKey) + 0.12) / 1.12);
	const float fill = saturate((dot(normal, StudioFill) + 0.3) / 1.3);
	const float rim = saturate(dot(normal, StudioRim));
	return room + key * float3(0.98, 0.95, 0.9) + fill * float3(0.14, 0.15, 0.17) + rim * float3(0.38, 0.41, 0.46);
}

// Keeps colours as they are and rolls off only what is brighter than the screen.
float3 StudioTone(float3 color)
{
	const float peak = max(color.r, max(color.g, color.b));
	const float start = 0.72;
	if (peak <= start)
	{
		return color;
	}
	const float room = 1.0 - start;
	const float shown = 1.0 - room * room / (peak + room - start);
	const float pale = 1.0 - 1.0 / (0.12 * (peak - shown) + 1.0);
	return lerp(color * (shown / peak), float3(shown, shown, shown), pale);
}

float4 StudioTexel(uint texture, uint sampler, float2 uv, float2 uvDx, float2 uvDy)
{
	return Textures[NonUniformResourceIndex(texture)].SampleGrad(Samplers[NonUniformResourceIndex(sampler)], uv, uvDx, uvDy);
}

float4 StudioShade(VertexOutput input, SceneViewportDraw draw, bool frontFacing)
{
	const StandardMaterialParameters material = StandardMaterialFromRows(Studio[input.Draw].Material);
	const uint sampler = material.MaterialSampler;
	const float2 uvDx = ddx(input.Uv);
	const float2 uvDy = ddy(input.Uv);
	const float3 worldDx = ddx(input.WorldPosition);
	const float3 worldDy = ddy(input.WorldPosition);
	const float3 normal = normalize(input.Normal);
	const float3 normalDx = ddx(normal);
	const float3 normalDy = ddy(normal);
	const bool translucent = (draw.Flags & 2u) != 0;
	if (!frontFacing && (material.Flags & StandardMaterialFlagDoubleSided) == 0)
	{
		discard;
	}

	StandardPbrTexels texels;
	texels.BaseColor = StudioTexel(material.BaseColorTexture, sampler, input.Uv, uvDx, uvDy);
	texels.MetallicRoughness = StudioTexel(material.MetallicRoughnessTexture, sampler, input.Uv, uvDx, uvDy).rgb;
	texels.HasNormal = material.NormalTexture != 0;
	texels.TangentNormal = StudioTexel(material.NormalTexture, sampler, input.Uv, uvDx, uvDy).rgb * 2.0 - 1.0;
	texels.Occlusion = StudioTexel(material.OcclusionTexture, sampler, input.Uv, uvDx, uvDy).r;
	texels.Emissive = StudioTexel(material.EmissiveTexture, sampler, input.Uv, uvDx, uvDy).rgb;
	const float3 eye = Constants.LightColor.xyz - input.WorldPosition * Constants.LightColor.w;
	const float3 view = normalize(eye);

	if ((material.Flags & StandardMaterialFlagLand) != 0u)
	{
		const LandMix land = LandOn(input.WorldPosition, normal, 0.0);
		float3 color = float3(0.0, 0.0, 0.0);
		for (int plane = 0; plane < 3; ++plane)
		{
			const float2 at = LandUv(input.WorldPosition, plane, material.AlphaCutoff, false);
			color += land.Planes[plane] * StudioTexel(material.BaseColorTexture, sampler, at,
				LandUv(input.WorldPosition + worldDx, plane, material.AlphaCutoff, false) - at,
				LandUv(input.WorldPosition + worldDy, plane, material.AlphaCutoff, false) - at).rgb;
		}
		texels.BaseColor.rgb = color;
	}

	const float3 tangent = normalize(input.Tangent.xyz - normal * dot(normal, input.Tangent.xyz) + float3(1.0e-20, 0.0, 0.0));
	const float3 bitangent = cross(normal, tangent) * (input.Tangent.w < 0.0 ? -1.0 : 1.0);
	StandardPbrSurface surface = StandardPbrResolve(material, texels, normal, tangent, bitangent, frontFacing);
	if (surface.Discard)
	{
		discard;
	}

	if ((material.Flags & StandardMaterialFlagCarPaint) != 0u)
	{
		surface.BaseColor = PaintOnSurface(surface.BaseColor, texels.MetallicRoughness.r, material.EmissiveShade, surface.Normal, view, input.Uv,
			max(length(uvDx), length(uvDy)));
	}

	if ((material.Flags & StandardMaterialFlagWater) != 0u)
	{
		const WaterSurface water = WaterOnSurface(surface.BaseColor, surface.PerceptualRoughness, surface.Normal, tangent, bitangent, input.Uv, 2.0,
			material.NormalScale, material.AlphaCutoff, 0.0);
		surface.BaseColor = water.BaseColor;
		surface.PerceptualRoughness = water.Roughness;
		surface.Normal = water.Normal;
	}

	// Lamps in a scene are as bright as they have to be there: here their colour counts.
	const float glow = max(surface.Emissive.r, max(surface.Emissive.g, surface.Emissive.b));
	const float3 emission = surface.Emissive * min(1.0, 1.6 / max(glow, 1.0e-4));
	float3 color = emission;

	if ((material.Flags & StandardMaterialFlagUnlit) == 0u)
	{
		StandardPbrStabilizeThin(surface, view);
		surface.PerceptualRoughness = StandardPbrSpecularAntiAlias(surface.PerceptualRoughness, normalDx, normalDy);
		const float3 right = Constants.LightDirection.xyz;
		const float3 front = cross(right, float3(0, 1, 0));
		const float3 n = surface.Normal;
		const float3 mirrored = reflect(-view, n);
		StandardPbrEnvironment studio;
		studio.Irradiance = StudioIrradiance(float3(dot(n, right), n.y, dot(n, front)));
		studio.Prefiltered = StudioRadiance(float3(dot(mirrored, right), mirrored.y, dot(mirrored, front)), saturate(surface.PerceptualRoughness));
		// The split-sum table as a curve.
		const float nDotV = saturate(dot(n, view));
		const float4 r = saturate(surface.PerceptualRoughness) * float4(-1.0, -0.0275, -0.572, 0.022) + float4(1.0, 0.0425, 1.04, -0.04);
		const float a = min(r.x * r.x, exp2(-9.28 * nDotV)) * r.x + r.y;
		studio.BrdfScale = -1.04 * a + r.z;
		studio.BrdfBias = 1.04 * a + r.w;
		color += StandardPbrEvaluateEnvironment(surface, view, studio);
	}

	color = StudioTone(max(color, float3(0.0, 0.0, 0.0)));
	const float alpha = translucent ? saturate(surface.Alpha) : 1.0;
	return float4(color * alpha, alpha);
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input, bool frontFacing : SV_IsFrontFace) : SV_Target0
{
	if (Constants.Mode == 1)
	{
		if ((Constants.OutputFlags & 2u) != 0)
		{
			const float2 away = (input.Uv - 0.5) * 2.0;
			const float light = lerp(1.7, 0.35, smoothstep(0.0, 1.35, length(away)));
			// Half a step of noise: a dark slope in eight bits shows its steps.
			const float noise = frac(sin(dot(input.Position.xy, float2(12.9898, 78.233))) * 43758.5453) - 0.5;
			return float4(max(Constants.ClearColor.rgb * light + noise * 0.0006, float3(0, 0, 0)), Constants.ClearColor.a);
		}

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
	if ((draw.Flags & 8u) != 0)
	{
		return StudioShade(input, draw, frontFacing != ((draw.Flags & 16u) != 0));
	}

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
