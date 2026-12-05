// Engine::PictureLayers: still images on the finished frame (display-referred RGBA8, sRGB
// encoded). Each layer is one pass that maps a pixel into the picture by its placement,
// samples it with a one-pixel soft edge and mixes it in linear light (straight alpha).
// Variants: PICTURE_COPY copies the frame into the target the layers draw over; PICTURE_CLEAR
// clears the picture beneath the scene; PICTURE_UNDER puts the placed scene over it;
// PICTURE_UPLOAD writes a decoded image (RGBA8 packed in a uint) into its texture.

struct SizeConstants
{
	uint4 Size; // xy: size.
};

struct PictureConstants
{
	uint4 Size;		// xy: frame size; z: blend (0 normal, 1 add, 2 multiply, 3 screen).
	float4 Matrix;	// Screen uv -> picture uv (row-major 2x2).
	float4 Offset;	// xy: offset; z: opacity.
	float4 Crop;	// The kept rectangle (min uv, max uv).
	float4 Pixels;	// xy: screen pixels per picture uv.
};

float3 PictureToLinear(float3 c)
{
	c = saturate(c);
	return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float3 PictureToDisplay(float3 c)
{
	c = saturate(c);
	return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

#if defined(PICTURE_COPY)

[[vk::push_constant]] ConstantBuffer<SizeConstants> Constants;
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

#elif defined(PICTURE_CLEAR)

[[vk::push_constant]] ConstantBuffer<SizeConstants> Constants;
[[vk::binding(0, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x < Constants.Size.x && id.y < Constants.Size.y)
	{
		Output[id.xy] = float4(0.0, 0.0, 0.0, 1.0);
	}
}

#elif defined(PICTURE_UPLOAD)

[[vk::push_constant]] ConstantBuffer<SizeConstants> Constants;
[[vk::binding(0, 0)]] StructuredBuffer<uint> Texels; // RGBA8 (r in the low byte), row-major from the top.
[[vk::binding(1, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Image;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Constants.Size.x || id.y >= Constants.Size.y)
	{
		return;
	}

	const uint t = Texels[id.y * Constants.Size.x + id.x];
	Image[id.xy] = float4(float(t & 0xffu), float((t >> 8) & 0xffu), float((t >> 16) & 0xffu), float(t >> 24)) / 255.0;
}

#else

[[vk::push_constant]] ConstantBuffer<PictureConstants> Constants;

// How much of the placed picture covers the pixel (its cropped rectangle, one-pixel soft edge)
// and where in the picture it lands.
float PictureCover(uint2 pixel, out float2 q)
{
	const float2 uv = (float2(pixel) + 0.5) / float2(Constants.Size.xy);
	q = float2(dot(Constants.Matrix.xy, uv), dot(Constants.Matrix.zw, uv)) + Constants.Offset.xy;
	const float2 inside = min(q - Constants.Crop.xy, Constants.Crop.zw - q) * Constants.Pixels.xy;
	return saturate(min(inside.x, inside.y) + 0.5) * saturate(Constants.Offset.z);
}

#if defined(PICTURE_UNDER)

[[vk::binding(0, 0)]] Texture2D<float4> Color; // The frame: the scene placed over black.
[[vk::binding(1, 0)]] Texture2D<float4> Under;
[[vk::binding(2, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	float2 q;
	const float cover = PictureCover(id.xy, q);
	const float3 scene = PictureToLinear(Color.Load(int3(id.xy, 0)).rgb);
	const float3 under = PictureToLinear(Under.Load(int3(id.xy, 0)).rgb);
	Output[id.xy] = float4(PictureToDisplay(scene + under * (1.0 - cover)), 1.0);
}

#else

[[vk::binding(0, 0)]] Texture2D<float4> Picture;
[[vk::binding(1, 0)]] SamplerState LinearClamp;
[[vk::binding(2, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	float2 q;
	const float cover = PictureCover(id.xy, q);

	if (cover <= 0.0)
	{
		return;
	}

	const float4 picture = Picture.SampleLevel(LinearClamp, q, 0.0);
	const float alpha = saturate(picture.a) * cover;
	const float3 below = PictureToLinear(Output[id.xy].rgb);
	const float3 above = PictureToLinear(picture.rgb);
	float3 mixed = above;

	switch (Constants.Size.z)
	{
	case 1u:
		mixed = below + above;
		break;
	case 2u:
		mixed = below * above;
		break;
	case 3u:
		mixed = 1.0 - (1.0 - below) * (1.0 - above);
		break;
	default:
		break;
	}

	Output[id.xy] = float4(PictureToDisplay(lerp(below, mixed, alpha)), 1.0);
}

#endif
#endif
