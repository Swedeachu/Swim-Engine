// Engine::VideoExport: the finished frame (display-referred RGBA8, sRGB encoded) packed for the
// encoder into a buffer that is read back. Size.z picks the layout:
//   0 NV12: Y' plane then interleaved CbCr, 8-bit, BT.709 limited range; one thread per 4x2 pixels;
//   1 P010: the same with 16-bit samples (10 bits, high-aligned); one thread per 2x2 pixels;
//   2 RGBA8 as it is; one thread per pixel.
// The encoded sRGB values are used as R'G'B' (the video transfer is treated as the display's).

struct ConvertConstants
{
	uint4 Size; // xy: frame size; z: layout.
};

[[vk::push_constant]] ConstantBuffer<ConvertConstants> Constants;
[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> Output;

float3 YCbCr(float3 rgb)
{
	rgb = saturate(rgb);
	const float y = dot(rgb, float3(0.2126, 0.7152, 0.0722));
	return float3(y, (rgb.b - y) / 1.8556, (rgb.r - y) / 1.5748);
}

float3 Pixel(uint2 p)
{
	return Color.Load(int3(min(p, Constants.Size.xy - 1u), 0)).rgb;
}

uint Luma8(float3 c)
{
	return uint(clamp(round(16.0 + 219.0 * YCbCr(c).x), 0.0, 255.0));
}

uint2 Chroma8(float2 cbcr)
{
	return uint2(clamp(round(128.0 + 224.0 * cbcr), 0.0, 255.0));
}

uint Luma10(float3 c)
{
	return uint(clamp(round(64.0 + 876.0 * YCbCr(c).x), 0.0, 1023.0)) << 6;
}

uint2 Chroma10(float2 cbcr)
{
	return uint2(clamp(round(512.0 + 896.0 * cbcr), 0.0, 1023.0)) << 6;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const uint width = Constants.Size.x;
	const uint height = Constants.Size.y;

	if (Constants.Size.z == 2u)
	{
		if (all(id.xy < Constants.Size.xy))
		{
			const float4 c = saturate(Color.Load(int3(id.xy, 0)));
			const uint4 b = uint4(round(c * 255.0));
			Output[id.y * width + id.x] = b.r | (b.g << 8) | (b.b << 16) | (255u << 24);
		}

		return;
	}

	if (Constants.Size.z == 0u)
	{
		// 4 x 2 pixels: two words of Y' (one per row), one word of CbCr (two samples).
		const uint2 origin = uint2(id.x * 4u, id.y * 2u);

		if (origin.x >= width || origin.y >= height)
		{
			return;
		}

		uint rows[2] = { 0u, 0u };
		float2 chroma[2] = { float2(0.0, 0.0), float2(0.0, 0.0) };

		for (uint r = 0u; r < 2u; ++r)
		{
			for (uint x = 0u; x < 4u; ++x)
			{
				const float3 c = Pixel(origin + uint2(x, r));
				rows[r] |= Luma8(c) << (8u * x);
				chroma[x / 2u] += YCbCr(c).yz * 0.25;
			}
		}

		const uint wordsPerRow = width / 4u;
		Output[origin.y * wordsPerRow + id.x] = rows[0];
		Output[(origin.y + 1u) * wordsPerRow + id.x] = rows[1];
		const uint2 c0 = Chroma8(chroma[0]);
		const uint2 c1 = Chroma8(chroma[1]);
		Output[height * wordsPerRow + id.y * wordsPerRow + id.x] = c0.x | (c0.y << 8) | (c1.x << 16) | (c1.y << 24);
		return;
	}

	// P010, 2 x 2 pixels: one word of Y' per row, one word of CbCr.
	const uint2 origin = id.xy * 2u;

	if (origin.x >= width || origin.y >= height)
	{
		return;
	}

	float2 chroma = float2(0.0, 0.0);
	const uint wordsPerRow = width / 2u;

	for (uint r = 0u; r < 2u; ++r)
	{
		const float3 a = Pixel(origin + uint2(0u, r));
		const float3 b = Pixel(origin + uint2(1u, r));
		chroma += (YCbCr(a).yz + YCbCr(b).yz) * 0.25;
		Output[(origin.y + r) * wordsPerRow + id.x] = Luma10(a) | (Luma10(b) << 16);
	}

	const uint2 c = Chroma10(chroma);
	Output[height * wordsPerRow + id.y * wordsPerRow + id.x] = c.x | (c.y << 16);
}
