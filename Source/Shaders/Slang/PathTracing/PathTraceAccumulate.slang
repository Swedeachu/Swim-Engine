// Temporal accumulation of the path tracer's radiance (the reconstruction fallback): history
// reprojected with the raster motion vectors, kept where the surface matches (normal and
// distance), averaged over up to MaxHistory frames (MaxHistoryMoving while the view moves, with
// the history clamped to the neighbourhood's spread so moving light does not ghost). Writes the
// result over the scene colour where the pixel was traced.

[[vk::binding(0, 0)]] Texture2D<float4> Radiance;
[[vk::binding(1, 0)]] Texture2D<float4> Surface;
[[vk::binding(2, 0)]] Texture2D<float4> Velocity;
[[vk::binding(3, 0)]] Texture2D<float4> History;		 // rgb: accumulated; a: frames.
[[vk::binding(4, 0)]] Texture2D<float4> HistorySurface; // The previous frame's Surface.
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> OutHistory;
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Color;
[[vk::binding(7, 0)]] SamplerState LinearSampler;

struct AccumulateConstants
{
	uint Width;
	uint Height;
	float MaxHistory;
	uint Flags; // 1: history valid; 2: the view moved; 4: debug history length; 8: one frame as it is (a denoiser follows).
	float CameraStep;
};

[[vk::push_constant]] ConstantBuffer<AccumulateConstants> Constants;

float Luminance(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const AccumulateConstants c = Constants;
	const uint2 pixel = id.xy;
	if (pixel.x >= c.Width || pixel.y >= c.Height)
	{
		return;
	}

	const float4 current = Radiance[pixel];
	if (current.a <= 0.0)
	{
		// With a denoiser after it this is its picture from before the see-through layers.
		OutHistory[pixel] = (c.Flags & 8u) != 0 ? float4(Color[pixel].rgb, 0.0) : float4(0.0, 0.0, 0.0, 0.0);
		return;
	}

	if ((c.Flags & 8u) != 0)
	{
		OutHistory[pixel] = float4(current.rgb, 1.0);
		Color[pixel] = float4(current.rgb, Color[pixel].a);
		return;
	}

	const float4 surface = Surface[pixel];
	float3 result = current.rgb;
	float frames = 1.0;

	if ((c.Flags & 1u) != 0 && surface.w > 0.0)
	{
		const float2 size = float2(c.Width, c.Height);
		const float2 uv = (float2(pixel) + 0.5) / size;
		const float2 previousUv = uv - Velocity[pixel].xy;
		if (all(previousUv >= 0.0) && all(previousUv < 1.0))
		{
			const int2 previousPixel = int2(previousUv * size);
			const float4 previousSurface = HistorySurface[previousPixel];
			const bool sameSurface = previousSurface.w > 0.0 && dot(previousSurface.xyz, surface.xyz) > 0.85 &&
				abs(previousSurface.w - surface.w) < 0.05 * surface.w + 0.05 + c.CameraStep;
			if (sameSurface)
			{
				const float4 history = History.SampleLevel(LinearSampler, previousUv, 0.0);
				float3 previous = history.rgb;
				if ((c.Flags & 2u) != 0)
				{
					// Moving: clamp the history into the neighbourhood's mean +- spread (luminance).
					float mean = 0.0;
					float meanSquared = 0.0;
					for (int y = -1; y <= 1; ++y)
					{
						for (int x = -1; x <= 1; ++x)
						{
							const int2 p = clamp(int2(pixel) + int2(x, y), int2(0, 0), int2(c.Width - 1, c.Height - 1));
							const float l = Luminance(Radiance[p].rgb);
							mean += l;
							meanSquared += l * l;
						}
					}
					mean /= 9.0;
					const float spread = sqrt(max(meanSquared / 9.0 - mean * mean, 0.0));
					const float l = Luminance(previous);
					const float clamped = clamp(l, mean - 3.0 * spread, mean + 3.0 * spread);
					previous *= l > 1.0e-6 ? clamped / l : 1.0;
				}
				frames = min(history.a + 1.0, c.MaxHistory);
				result = lerp(previous, current.rgb, 1.0 / frames);
			}
		}
	}

	OutHistory[pixel] = float4(result, frames);
	Color[pixel] = (c.Flags & 4u) != 0 ? float4(frames / c.MaxHistory, frames / c.MaxHistory, frames / c.MaxHistory, 1.0)
									   : float4(result, Color[pixel].a);
}
