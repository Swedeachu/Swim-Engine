// Texel detail, second half. The denoised frame was traced at a lower, jittered resolution: its
// texture detail is blurred and shifts from frame to frame, worst where texels are about a pixel
// (distant and zoomed views). Where PathTraceDetail found a voxel texel, the frame's detail is
// replaced: the lighting (the frame over the albedo, blurred by about one render pixel along the
// same face, outliers dropped) times the output-size albedo (the texture's detail, still and
// sharp).

[[vk::binding(0, 0)]] Texture2D<float4> Albedo; // PathTraceDetail's output (a: its surface key).
[[vk::binding(1, 0)]] Texture2D<float4> Color;	 // The denoised frame.
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

struct ApplyConstants
{
	uint Width;
	uint Height;
	float Sigma;	// The blur's standard deviation in output pixels.
	float Strength; // 0: the frame as it is, 1: the full replacement.
};

[[vk::push_constant]] ConstantBuffer<ApplyConstants> Constants;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const ApplyConstants c = Constants;
	const int2 pixel = int2(id.xy);
	if (pixel.x >= int(c.Width) || pixel.y >= int(c.Height))
	{
		return;
	}

	const float4 color = Color[pixel];
	const float4 sharp = Albedo[pixel];
	if (sharp.a <= 0.0 || c.Strength <= 0.0)
	{
		Output[pixel] = color;
		return;
	}

	// Over the pixels of the same face only: the blur never crosses a block edge, an entity or
	// the sky, so straight edges stay straight. The face's light is its blurred colour over its
	// blurred albedo (sums, never per-pixel quotients, which blow up a channel a texture barely
	// has); a second pass drops pixels whose brightness stands out from that (particles in
	// front, the denoiser's speckles), so they neither spread into blots nor tint a face.
	const uint axis = uint(sharp.a / 65536.0);
	const float t = sharp.a - float(axis) * 65536.0;
	const float tolerance = 0.03 * t + 0.1;
	const float falloff = -0.5 / max(c.Sigma * c.Sigma, 1.0e-3);
	const int step = max(1, int(round(c.Sigma)));
	const float3 luma = float3(0.2126, 0.7152, 0.0722);
	float3 colors[25];
	float3 albedos[25];
	float weight[25];
	float3 sumColor = float3(0.0, 0.0, 0.0);
	float3 sumAlbedo = float3(0.0, 0.0, 0.0);
	float sumWeight = 0.0;
	for (int y = -2; y <= 2; ++y)
	{
		for (int x = -2; x <= 2; ++x)
		{
			const int k = (y + 2) * 5 + (x + 2);
			const int2 p = clamp(pixel + int2(x, y) * step, int2(0, 0), int2(c.Width - 1, c.Height - 1));
			const float4 a = Albedo[p];
			const uint otherAxis = uint(a.a / 65536.0);
			const bool same = a.a > 0.0 && otherAxis == axis && abs(a.a - float(otherAxis) * 65536.0 - t) < tolerance;
			weight[k] = same ? exp(float((x * x + y * y) * step * step) * falloff) : 0.0;
			colors[k] = Color[p].rgb;
			albedos[k] = a.rgb;
			sumColor += colors[k] * weight[k];
			sumAlbedo += albedos[k] * weight[k];
			sumWeight += weight[k];
		}
	}

	const float light = dot(sumColor, luma) / max(dot(sumAlbedo, luma), 1.0e-4);
	float3 robustColor = float3(0.0, 0.0, 0.0);
	float3 robustAlbedo = float3(0.0, 0.0, 0.0);
	float robustWeight = 0.0;
	for (int k = 0; k < 25; ++k)
	{
		const float expected = max(light * (dot(albedos[k], luma) + 0.02), 1.0e-4);
		const float deviation = (dot(colors[k], luma) - expected) / (0.5 * expected);
		const float w = weight[k] * exp(-deviation * deviation);
		robustColor += colors[k] * w;
		robustAlbedo += albedos[k] * w;
		robustWeight += w;
	}

	if (robustWeight < sumWeight * 0.05)
	{
		robustColor = sumColor;
		robustAlbedo = sumAlbedo;
		robustWeight = sumWeight;
	}

	robustWeight = max(robustWeight, 1.0e-6);
	const float3 predicted = (robustColor / robustWeight) * (sharp.rgb + 0.02) / (robustAlbedo / robustWeight + 0.02);
	// Much brighter than its face's light explains: something in front of it (snow, rain, a
	// particle) that the frame keeps as it is.
	const float keep = saturate((dot(color.rgb, luma) / max(dot(predicted, luma), 1.0e-4) - 1.6) / 0.6);
	Output[pixel] = float4(lerp(color.rgb, lerp(predicted, color.rgb, keep), c.Strength), color.a);
}
