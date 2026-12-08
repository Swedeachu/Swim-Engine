// A detective's scan of the finished frame (Engine::ScanVision), display-referred:
//  - the world sinks toward a cold tint of its own brightness;
//  - geometry edges glow: the Laplacian of the view distance over a pixel cross, relative to
//    the distance, is ~0 across any flat surface whatever its slope and large at folds and
//    silhouettes, so only real edges light (fading with distance);
//  - a pulse front sweeps out from an origin (a soft band at PulseRadius with a dim wake
//    behind it), brightening the edges it crosses and showing a faint world-space grid;
//  - a whisper of scanlines.
#include "Features/FeatureCommon.slang"

struct ScanFrame
{
	float4 Forward; // w: tan(half horizontal fov).
	float4 Right;	// w: tan(half vertical fov).
	float4 Up;
	float4 Camera;	 // xyz: world position, w: 1.
	float4 DepthRow; // The view-projection's z row.
	float4 ClipRow;	 // Its w row.
	float4 Tint;	 // rgb, w: amount.
	float4 Edge;	 // rgb, w: strength.
	float4 Origin;	 // xyz, w: pulse radius (< 0: none).
	float4 Pulse;	 // rgb, w: strength.
	float4 Params;	 // x: edge range, y: pulse width, z: grid spacing, w: time.
	uint4 Size;		 // xy: frame size.
};

[[vk::binding(0, 0)]] StructuredBuffer<ScanFrame> Frame;
[[vk::binding(1, 0)]] Texture2D<float4> Color;
[[vk::binding(2, 0)]] Texture2D<float> Depth;
[[vk::binding(3, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

static const float Far = 4000.0;

float3 ScanRay(ScanFrame frame, int2 pixel)
{
	const float2 uv = (float2(pixel) + 0.5) / float2(frame.Size.xy);
	return FeatureViewRay(uv, frame.Forward, frame.Right, frame.Up);
}

// The distance along a pixel's view ray to the depth there (reverse-Z: 0 is the sky).
// depth = (Zc + t Zr) / (Wc + t Wr), solved for t.
float ScanDistance(ScanFrame frame, int2 pixel)
{
	pixel = clamp(pixel, int2(0, 0), int2(frame.Size.xy) - 1);
	const float depth = Depth.Load(int3(pixel, 0));
	if (depth <= 1.0e-7)
	{
		return Far;
	}
	const float3 ray = ScanRay(frame, pixel);
	const float zc = dot(frame.DepthRow, frame.Camera);
	const float wc = dot(frame.ClipRow, frame.Camera);
	const float zr = dot(frame.DepthRow.xyz, ray);
	const float wr = dot(frame.ClipRow.xyz, ray);
	const float t = (zc - depth * wc) / max(depth * wr - zr, 1.0e-6);
	return clamp(t, 0.0, Far);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	const ScanFrame frame = Frame[0];
	if (id.x >= frame.Size.x || id.y >= frame.Size.y)
	{
		return;
	}
	const int2 pixel = int2(id.xy);
	float4 color = Color.Load(int3(pixel, 0));
	const float amount = frame.Tint.w;

	// The world, cold and dim.
	const float luminance = FeatureLuminance(color.rgb);
	const float3 cold = frame.Tint.rgb * (luminance * 1.6 + 0.015);
	float3 result = lerp(color.rgb, cold, amount * 0.7);

	const float t = ScanDistance(frame, pixel);
	if (t < Far)
	{
		// Edges: curvature of the distance field across a cross of pixels (two scales, so
		// thin and broad folds both show).
		const float l = ScanDistance(frame, pixel + int2(-1, 0));
		const float r = ScanDistance(frame, pixel + int2(1, 0));
		const float u = ScanDistance(frame, pixel + int2(0, -1));
		const float d = ScanDistance(frame, pixel + int2(0, 1));
		const float curvature = abs(l + r + u + d - 4.0 * t) / max(t, 0.05);
		const float jump = max(max(abs(l - t), abs(r - t)), max(abs(u - t), abs(d - t))) / max(t, 0.05);
		const float edge = saturate(smoothstep(0.015, 0.09, curvature) + smoothstep(0.04, 0.2, jump));
		const float near = exp(-t / frame.Params.x);

		// The pulse: a soft front and a dim wake behind it.
		const float3 world = frame.Camera.xyz + ScanRay(frame, pixel) * t;
		float band = 0.0;
		float wake = 0.0;
		if (frame.Origin.w >= 0.0)
		{
			const float s = distance(world, frame.Origin.xyz);
			const float x = (s - frame.Origin.w) / frame.Params.y;
			band = exp(-x * x) * frame.Pulse.w;
			wake = s < frame.Origin.w ? exp((s - frame.Origin.w) / (frame.Params.y * 8.0)) * 0.3 * frame.Pulse.w : 0.0;
		}

		// A faint world grid (the floor and walls' own lines), seen where the pulse is.
		float grid = 0.0;
		if (frame.Params.z > 0.0)
		{
			const float3 g = abs(frac(world / frame.Params.z + 0.5) - 0.5) * frame.Params.z;
			const float lineWidth = 0.02 + t * 0.0015;
			const float3 lines = 1.0 - smoothstep(lineWidth * 0.5, lineWidth, g);
			grid = saturate(lines.x + lines.y + lines.z) * 0.6;
		}

		const float reveal = band + wake;
		result += amount * frame.Edge.rgb * edge * frame.Edge.w * (0.2 + 0.8 * near) * (1.0 + 3.0 * band);
		result += amount * frame.Pulse.rgb * (band * 0.14 + grid * reveal * 0.35) * (0.4 + 0.6 * near);
	}

	// Scanlines, barely there.
	result *= 1.0 - amount * 0.03 * (0.5 + 0.5 * sin(float(pixel.y) * 3.14159265));
	Output[id.xy] = float4(result, color.a);
}
