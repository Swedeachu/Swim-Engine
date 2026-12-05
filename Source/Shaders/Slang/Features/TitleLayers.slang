// Engine::TitleLayers: text over the finished frame (display-referred RGBA8, sRGB encoded).
// Each layer is one dispatch over its screen rectangle. A pixel maps into the layer's own
// space (its glyph quads), takes the union of the glyphs' multi-channel distance fields
// (median of three channels, in layer pixels) and composites, in linear light: the drop
// shadow (the stroked shape, offset and softened), the outer stroke, then the fill.
// Variants: TITLE_COPY copies the frame into the target the layers draw over;
// TITLE_ATLAS writes uploaded rows of the glyph atlas.

#if defined(TITLE_COPY)

struct CopyConstants
{
	uint4 Size;
};

[[vk::push_constant]] ConstantBuffer<CopyConstants> Constants;
[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x < Constants.Size.x && id.y < Constants.Size.y)
	{
		Output[id.xy] = Color.Load(int3(id.xy, 0));
	}
}

#elif defined(TITLE_ATLAS)

struct AtlasConstants
{
	uint4 Size; // x: page size; y: first row; z: rows.
};

[[vk::push_constant]] ConstantBuffer<AtlasConstants> Constants;
[[vk::binding(0, 0)]] StructuredBuffer<uint> Texels; // RGB8 packed in the low bytes, row-major.
[[vk::binding(1, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Atlas;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Size.x || id.y >= Constants.Size.z)
	{
		return;
	}

	const uint t = Texels[id.y * Constants.Size.x + id.x];
	Atlas[uint2(id.x, Constants.Size.y + id.y)] =
		float4(float(t & 0xffu), float((t >> 8) & 0xffu), float((t >> 16) & 0xffu), 255.0) / 255.0;
}

#else

struct LayerConstants
{
	uint4 Rect;			 // Screen pixels: x, y, width, height of the dispatch.
	uint4 Glyphs;		 // x: first glyph; y: count.
	float4 Inverse;		 // Screen pixels -> layer pixels (row-major 2x2).
	float4 Origin;		 // xy: the layer's origin on screen; z: layer pixels per unit of median - 0.5; w: screen pixels per layer pixel.
	float4 Fill;		 // rgb linear, a: opacity.
	float4 StrokeColor;	 // rgb, a: stroke width (layer pixels).
	float4 ShadowColor;	 // rgb, a: shadow opacity.
	float4 ShadowParams; // xy: offset (layer pixels), z: softness (layer pixels).
};

struct TitleGlyph
{
	float4 Quad; // Layer pixels (y down): min xy, max xy.
	float4 Uv;	 // Atlas uv: min, max.
};

[[vk::push_constant]] ConstantBuffer<LayerConstants> Constants;
[[vk::binding(0, 0)]] StructuredBuffer<TitleGlyph> Glyphs;
[[vk::binding(1, 0)]] Texture2D<float4> Atlas;
[[vk::binding(2, 0)]] SamplerState LinearClamp;
[[vk::binding(3, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

float3 TitleToLinear(float3 c)
{
	c = saturate(c);
	return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float3 TitleToDisplay(float3 c)
{
	c = saturate(c);
	return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float Median(float3 v)
{
	return max(min(v.r, v.g), min(max(v.r, v.g), v.b));
}

// Signed distance to the text (layer pixels, positive inside); very negative far away.
float TextDistance(float2 p)
{
	float best = -1.0e6;

	for (uint i = 0; i < Constants.Glyphs.y; ++i)
	{
		const TitleGlyph g = Glyphs[Constants.Glyphs.x + i];

		if (any(p < g.Quad.xy) || any(p > g.Quad.zw))
		{
			continue;
		}

		const float2 f = (p - g.Quad.xy) / max(g.Quad.zw - g.Quad.xy, 1e-4);
		const float2 uv = lerp(g.Uv.xy, g.Uv.zw, f);
		const float sd = Median(Atlas.SampleLevel(LinearClamp, uv, 0.0).rgb);
		best = max(best, (sd - 0.5) * Constants.Origin.z);
	}

	return best;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Rect.z || id.y >= Constants.Rect.w)
	{
		return;
	}

	const uint2 pixel = Constants.Rect.xy + id.xy;
	const float2 d = float2(pixel) + 0.5 - Constants.Origin.xy;
	const float2 p = float2(dot(Constants.Inverse.xy, d), dot(Constants.Inverse.zw, d));
	// Antialiasing over one screen pixel.
	const float aa = max(Constants.Origin.w, 1e-4);
	const float opacity = saturate(Constants.Fill.a);
	const float stroke = max(Constants.StrokeColor.a, 0.0);
	float3 color = TitleToLinear(Output[pixel].rgb);

	if (Constants.ShadowColor.a > 0.0)
	{
		const float ds = TextDistance(p - Constants.ShadowParams.xy) + stroke;
		const float soft = max(Constants.ShadowParams.z, 0.5 / aa);
		const float shadow = smoothstep(-soft, soft, ds) * saturate(Constants.ShadowColor.a) * opacity;
		color = lerp(color, Constants.ShadowColor.rgb, shadow);
	}

	const float dist = TextDistance(p);

	if (stroke > 0.0)
	{
		color = lerp(color, Constants.StrokeColor.rgb, saturate((dist + stroke) * aa + 0.5) * opacity);
	}

	color = lerp(color, Constants.Fill.rgb, saturate(dist * aa + 0.5) * opacity);
	Output[pixel] = float4(TitleToDisplay(color), 1.0);
}

#endif
