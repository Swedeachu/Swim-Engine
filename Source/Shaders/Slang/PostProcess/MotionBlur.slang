// Per-pixel motion blur (RenderSettings::MotionBlur, docs/PostProcess.md): a reconstruction
// filter in the line of McGuire et al. 2012 (tile max / neighbour max, scatter as gather),
// with the sample weights, mirrored pairs and interleaved gradient noise of Jimenez 2014 and
// a second sampling direction along the pixel's own motion (Guertin et al. 2014). Linear HDR,
// after TAA. Five programs, one per MOTION_BLUR_PASS:
//  0 MotionBlurPrepare: velocity (UV per frame) or the camera's reprojection to half-velocity
//    in pixels, clamped to MaxRadius, packed with the view depth;
//  1 MotionBlurTileRows: the longest half-velocity (and shortest length) of TileSize pixels
//    along each row;
//  2 MotionBlurTiles: the same down TileSize rows (one texel per tile);
//  3 MotionBlurNeighbors: the longest of the 3x3 tiles around each tile;
//  4 MotionBlurGather: Samples taps along the neighbourhood's and the pixel's motion.
// MotionBlurAccumulate (MOTION_BLUR_ACCUMULATE) averages sub-frames.

#ifndef MOTION_BLUR_PASS
#define MOTION_BLUR_PASS 0
#endif

struct MotionBlurConstants
{
	uint2 Size;		 // Full resolution.
	uint2 TileCount; // ceil(Size / TileSize).
	float Scale;	 // Velocity UV per frame times Size to half-velocity pixels: 0.5 * exposure * strength.
	float MaxRadius; // Longest half-velocity, pixels (= TileSize at most).
	uint TileSize;
	uint Samples; // Even.
	uint Mode;	  // 0: velocity buffer, 1: camera only, 2: objects (velocity less the camera's, plus CameraShare of it).
	uint Frame;	  // Noise seed (0 without TAA).
	float DepthScale;
	float CameraShare; // Mode 2.
};

#if !defined(MOTION_BLUR_ACCUMULATE)
[[vk::push_constant]] ConstantBuffer<MotionBlurConstants> Constants;
#endif

static const float OverlayDepth = 0.99; // ForwardOverlayDepth: the first-person layer lies above it.
static const float FarDepth = 60000.0;	// View depth stored for the sky (half precision holds it).

#if defined(MOTION_BLUR_ACCUMULATE)

struct AccumulateConstants
{
	uint2 Size;
	uint Index;
	uint Reserved;
};

[[vk::push_constant]] ConstantBuffer<AccumulateConstants> Accumulate;

[[vk::binding(0, 0)]] Texture2D<float4> Source;
[[vk::binding(1, 0)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> Sum;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Accumulate.Size))
	{
		return;
	}
	const float4 color = Source.Load(int3(id.xy, 0));
	const float4 sum = Accumulate.Index == 0u ? color : Sum[id.xy] + color;
	Sum[id.xy] = sum;
	Output[id.xy] = sum / float(Accumulate.Index + 1u);
}

#elif MOTION_BLUR_PASS == 0

// Row-major (clip = M * v): this frame's unjittered view-projection inverted, last frame's,
// and rows 2 and 3 of the inverse projection (view depth from the depth buffer).
struct MotionBlurView
{
	float4 InverseViewProjection[4];
	float4 PreviousViewProjection[4];
	float4 InverseProjection[2];
};

[[vk::binding(0, 0)]] Texture2D<float2> Velocity;
[[vk::binding(1, 0)]] Texture2D<float> Depth;
[[vk::binding(2, 0)]] StructuredBuffer<MotionBlurView> View;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Packed;

float4 Transform(float4 rows[4], float4 v)
{
	return float4(dot(rows[0], v), dot(rows[1], v), dot(rows[2], v), dot(rows[3], v));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size))
	{
		return;
	}
	const MotionBlurView view = View[0];
	const float depth = Depth.Load(int3(id.xy, 0));
	const float2 uv = (float2(id.xy) + 0.5) / float2(Constants.Size);
	const float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
	const float4 clip = float4(ndc, depth, 1.0);
	const float4 viewPoint = float4(0.0, 0.0, dot(view.InverseProjection[0], clip), dot(view.InverseProjection[1], clip));
	const float viewDepth = viewPoint.w > 1.0e-6 ? min(-viewPoint.z / viewPoint.w, FarDepth) : FarDepth;

	float2 motion = float2(0.0, 0.0); // UV of this frame minus UV of the previous.
	const bool overlay = depth >= OverlayDepth;
	// The sky clears the velocity target: it moves with the camera's turn in both modes.
	if (Constants.Mode == 0u && depth > 0.0)
	{
		motion = Velocity.Load(int3(id.xy, 0));
	}
	else if (!overlay)
	{
		// Homogeneous all the way: a sky point (w = 0) moves with the rotation only.
		const float4 world = Transform(view.InverseViewProjection, clip);
		const float4 before = Transform(view.PreviousViewProjection, world);
		if (before.w > 1.0e-6)
		{
			motion = (ndc - before.xy / before.w) * float2(0.5, -0.5);
		}
		if (Constants.Mode == 2u)
		{
			// Objects: the velocity buffer less the camera's reprojection is the object's own
			// motion; the camera keeps only a share of its streak.
			const float2 own = depth > 0.0 ? Velocity.Load(int3(id.xy, 0)) - motion : float2(0.0, 0.0);
			motion = own + motion * Constants.CameraShare;
		}
	}

	float2 blur = motion * float2(Constants.Size) * Constants.Scale;
	const float length2 = dot(blur, blur);
	if (!(length2 < 1.0e12))
	{
		blur = float2(0.0, 0.0); // NaN or absurd.
	}
	else if (length2 > Constants.MaxRadius * Constants.MaxRadius)
	{
		blur *= Constants.MaxRadius * rsqrt(length2);
	}
	Packed[id.xy] = float4(blur, viewDepth, 0.0);
}

#elif MOTION_BLUR_PASS == 1 || MOTION_BLUR_PASS == 2

// xy: the longest half-velocity, z: the shortest length.
[[vk::binding(0, 0)]] Texture2D<float4> Input;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
#if MOTION_BLUR_PASS == 1
	const uint2 size = uint2(Constants.TileCount.x, Constants.Size.y);
	const uint2 stride = uint2(1u, 0u);
	const uint limit = Constants.Size.x;
	const uint start = id.x * Constants.TileSize;
	const uint2 origin = uint2(start, id.y);
#else
	const uint2 size = Constants.TileCount;
	const uint2 stride = uint2(0u, 1u);
	const uint limit = Constants.Size.y;
	const uint start = id.y * Constants.TileSize;
	const uint2 origin = uint2(id.x, start);
#endif
	if (any(id.xy >= size))
	{
		return;
	}
	float2 longest = float2(0.0, 0.0);
	float longestLength = 0.0;
	float shortest = 1.0e6;
	const uint count = min(Constants.TileSize, limit - start);
	for (uint i = 0u; i < count; ++i)
	{
		const float4 v = Input.Load(int3(origin + stride * i, 0));
		const float length2 = dot(v.xy, v.xy);
		if (length2 > longestLength)
		{
			longestLength = length2;
			longest = v.xy;
		}
#if MOTION_BLUR_PASS == 1
		shortest = min(shortest, sqrt(length2));
#else
		shortest = min(shortest, v.z);
#endif
	}
	Output[id.xy] = float4(longest, shortest, 0.0);
}

#elif MOTION_BLUR_PASS == 3

[[vk::binding(0, 0)]] Texture2D<float4> Tiles;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.TileCount))
	{
		return;
	}
	float2 longest = float2(0.0, 0.0);
	float longestLength = 0.0;
	float shortest = 1.0e6;
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			const int2 tile = clamp(int2(id.xy) + int2(x, y), int2(0, 0), int2(Constants.TileCount) - 1);
			const float4 v = Tiles.Load(int3(tile, 0));
			const float length2 = dot(v.xy, v.xy);
			if (length2 > longestLength)
			{
				longestLength = length2;
				longest = v.xy;
			}
			shortest = min(shortest, v.z);
		}
	}
	Output[id.xy] = float4(longest, shortest, 0.0);
}

#else

[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] Texture2D<float4> Packed;
[[vk::binding(2, 0)]] Texture2D<float4> Neighbors;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> Output;

float InterleavedGradientNoise(float2 pixel)
{
	return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

// x: the sample lies behind the centre, y: in front of it (soft, relative to the nearer depth).
float2 DepthCompare(float centerDepth, float sampleDepth)
{
	const float d = (sampleDepth - centerDepth) * Constants.DepthScale / max(min(centerDepth, sampleDepth), 1.0e-3);
	return saturate(0.5 + float2(d, -d));
}

// A sample counts as background where the centre's blur reaches it and as foreground where
// its own blur reaches the centre (scatter as gather).
float SampleWeight(float centerDepth, float sampleDepth, float offset, float centerSpread, float sampleSpread)
{
	const float2 spread = saturate(float2(centerSpread, sampleSpread) - offset + 1.0);
	return dot(DepthCompare(centerDepth, sampleDepth), spread);
}

int2 Tap(float2 position)
{
	return clamp(int2(floor(position)), int2(0, 0), int2(Constants.Size) - 1);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size))
	{
		return;
	}
	const float4 center = Color.Load(int3(id.xy, 0));
	const float2 seed = float2(id.xy) + 5.588238 * float(Constants.Frame & 63u);
	const float noise = InterleavedGradientNoise(seed);
	// Jittering the tile lookup by up to a quarter tile hides the tile grid.
	const float2 jitter = (float2(noise, InterleavedGradientNoise(seed.yx + 17.0)) - 0.5) * (0.5 * float(Constants.TileSize));
	const int2 tile = clamp(int2((float2(id.xy) + jitter) / float(Constants.TileSize)), int2(0, 0), int2(Constants.TileCount) - 1);
	const float4 neighbors = Neighbors.Load(int3(tile, 0));
	const float maxLength = length(neighbors.xy);
	if (maxLength < 0.5)
	{
		Output[id.xy] = center;
		return;
	}

	const float4 here = Packed.Load(int3(id.xy, 0));
	const float centerSpread = length(here.xy);
	const float centerDepth = here.z;
	// The second direction: the pixel's own motion where it turns away from the neighbourhood's.
	float2 second = neighbors.xy;
	if (centerSpread >= 0.5 && abs(dot(here.xy, neighbors.xy)) < 0.996 * centerSpread * maxLength)
	{
		second = here.xy * (maxLength / centerSpread);
	}
	const float2 origin = float2(id.xy) + 0.5;
	const uint pairs = Constants.Samples / 2u;
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	float weight = 0.0;
	for (uint i = 0u; i < pairs; ++i)
	{
		const float t = (float(i) + noise) / float(pairs);
		const float2 offset = ((i & 1u) != 0u ? second : neighbors.xy) * t;
		const float offsetLength = maxLength * t;
		const int2 p0 = Tap(origin + offset);
		const int2 p1 = Tap(origin - offset);
		const float4 s0 = Packed.Load(int3(p0, 0));
		const float4 s1 = Packed.Load(int3(p1, 0));
		const float spread0 = length(s0.xy);
		const float spread1 = length(s1.xy);
		float w0 = SampleWeight(centerDepth, s0.z, offsetLength, centerSpread, spread0);
		float w1 = SampleWeight(centerDepth, s1.z, offsetLength, centerSpread, spread1);
		// Mirrored pairs (Jimenez 2014): a foreground edge lends its weight to both sides.
		const bool2 mirror = bool2(s0.z > s1.z, spread1 > spread0);
		const float mirrored0 = all(mirror) ? w1 : w0;
		const float mirrored1 = any(mirror) ? w1 : w0;
		sum += mirrored0 * Color.Load(int3(p0, 0)) + mirrored1 * Color.Load(int3(p1, 0));
		weight += mirrored0 + mirrored1;
	}
	const float scale = 1.0 / float(pairs * 2u);
	Output[id.xy] = sum * scale + (1.0 - weight * scale) * center;
}

#endif
