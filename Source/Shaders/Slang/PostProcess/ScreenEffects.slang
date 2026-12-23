// Screen effects (RenderSettings::Effects, Grade and Fx): one pass over the finished,
// display-referred frame (RGBA8, sRGB encoded) for edits, transitions, grading and hit effects.
// In linear light, in this order:
//  shockwave rings bend the lookup position (refraction);
//  directional (motion) and radial (zoom) blur: 16 jittered taps along the streak;
//  chromatic aberration: red and blue taps pushed out from the centre;
//  sharpening (an unsharp mask from the four neighbours), exposure gain;
//  the colour grade (ScreenGrade.cpp's ApplyColorGrade is its CPU definition): white
//  balance, lift/gain/gamma, contrast around a pivot, saturation and vibrance, split toning,
//  a 3D LUT on the display encoding, then the highlight shoulder;
//  additive spark streaks and the lens flare (before the shoulder, so they roll off too);
//  vignette, film grain, flash (a screen blend toward FlashColor), fade (a cover of
//  FadeColor), then the letterbox (or pillarbox) bars in black.
// The frame renderer skips the pass when every effect is off and the grade is neutral.

struct ScreenEffectConstants
{
	uint2 OutputSize;
	float2 InvSize;		// 1 / OutputSize.
	float2 Motion;		// The whole motion streak in UV units (centred on the pixel).
	float ZoomBlur;		// Streak length as a fraction of the way to ZoomCenter.
	float Chromatic;	// Red/blue split at the corners in UV units.
	float2 ZoomCenter;	// UV.
	float Gain;			// Exposure multiplier.
	float Flash;		// 0..1.
	float3 FlashColor;	// Linear.
	float Fade;			// 0..1.
	float3 FadeColor;	// Linear.
	float Vignette;		// 0..1.
	float2 Bars;		// Letterbox bar height / pillarbox bar width, fractions of the frame per side.
	uint Taps;			// 1 = no blur.
	uint Reserved;
};

// GpuScreenGrade (ScreenGrade.h).
struct ScreenGradeParams
{
	float4 Lift;
	float4 InvGamma;
	float4 Gain;
	float4 WhiteBalance[3];
	float4 Tone;	// Saturation, vibrance, contrast, pivot.
	float4 Shadow;
	float4 Mid;
	float4 High;
	float4 Misc;	// Shoulder, LUT blend, LUT size, grain.
	float4 LutMin;
	float4 LutMax;
	float4 Misc2;	// Sharpen, grain seed, retro pixel size, scanlines.
	uint4 Counts;	// Flags (1 colour, 2 LUT), shockwaves, sparks, colour levels.
	float4 Shockwaves[16];
	float4 Flare[2]; // (centre px, core radius px, brightness), (rgb, streak).
	float4 Misc3;	 // Downscale (1 = off), composite bleed, crisp, phosphor mask.
	float4 Misc4;	 // Curve, dot crawl, scanline pitch (pixels, 0 = the picture's lines).
};

struct SparkSegment
{
	float4 Points; // x0, y0, x1, y1 in pixels.
	float4 Color;  // rgb times brightness, w = width in pixels.
};

[[vk::push_constant]] ConstantBuffer<ScreenEffectConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float4> Source;
[[vk::binding(1, 0)]] SamplerState LinearClamp;
[[vk::binding(2, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;
[[vk::binding(3, 0)]] StructuredBuffer<ScreenGradeParams> Grade;
[[vk::binding(4, 0)]] StructuredBuffer<float4> Lut; // Size^3 entries, red fastest (rgb).
[[vk::binding(5, 0)]] StructuredBuffer<SparkSegment> Sparks;

float3 SrgbToLinear(float3 c)
{
	c = saturate(c);
	return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float3 LinearToSrgb(float3 c)
{
	c = saturate(c);
	return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float3 Tap(float2 uv)
{
	return SrgbToLinear(Source.SampleLevel(LinearClamp, uv, 0.0).rgb);
}

// The frame at uv with the colour split: red pushed outward, blue inward.
float3 SplitTap(float2 uv)
{
	if (Constants.Chromatic <= 0.0)
	{
		return Tap(uv);
	}

	const float2 split = (uv - 0.5) * 2.0 * Constants.Chromatic;
	return float3(Tap(uv + split).r, Tap(uv).g, Tap(uv - split).b);
}

// Interleaved gradient noise: a per-pixel tap offset that turns streak banding into fine grain.
float Jitter(uint2 pixel)
{
	return frac(52.9829189 * frac(dot(float2(pixel), float2(0.06711056, 0.00583715))));
}

float Luma(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

uint Hash(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

float3 LutAt(uint3 i, uint size)
{
	return Lut[(i.z * size + i.y) * size + i.x].rgb;
}

float3 SampleLut(float3 encoded, ScreenGradeParams g)
{
	const uint size = uint(g.Misc.z);
	const float3 range = g.LutMax.xyz - g.LutMin.xyz;
	const float3 u = saturate((encoded - g.LutMin.xyz) / max(range, 1e-6));
	const float3 x = u * float(size - 1);
	const uint3 i0 = min(uint3(x), uint3(size - 2, size - 2, size - 2));
	const uint3 i1 = i0 + 1;
	const float3 f = x - float3(i0);
	const float3 c00 = lerp(LutAt(uint3(i0.x, i0.y, i0.z), size), LutAt(uint3(i1.x, i0.y, i0.z), size), f.x);
	const float3 c10 = lerp(LutAt(uint3(i0.x, i1.y, i0.z), size), LutAt(uint3(i1.x, i1.y, i0.z), size), f.x);
	const float3 c01 = lerp(LutAt(uint3(i0.x, i0.y, i1.z), size), LutAt(uint3(i1.x, i0.y, i1.z), size), f.x);
	const float3 c11 = lerp(LutAt(uint3(i0.x, i1.y, i1.z), size), LutAt(uint3(i1.x, i1.y, i1.z), size), f.x);
	return lerp(lerp(c00, c10, f.y), lerp(c01, c11, f.y), f.z);
}

float3 ColorGrade(float3 c, ScreenGradeParams g)
{
	c = float3(dot(g.WhiteBalance[0].xyz, c), dot(g.WhiteBalance[1].xyz, c), dot(g.WhiteBalance[2].xyz, c));
	c = pow(max((c + g.Lift.xyz * (1.0 - c)) * g.Gain.xyz, 0.0), g.InvGamma.xyz);
	const float pivot = g.Tone.w;
	c = select(c > 0.0, pivot * pow(max(c, 1e-20) / pivot, g.Tone.z), 0.0);
	const float luma = Luma(c);
	const float chroma = saturate(max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)));
	const float saturation = g.Tone.x * (1.0 + g.Tone.y * (1.0 - chroma));
	c = max(luma + (c - luma) * saturation, 0.0);
	const float l = saturate(Luma(c));
	const float ws = (1.0 - l) * (1.0 - l);
	const float wh = l * l;
	const float wm = max(1.0 - ws - wh, 0.0);
	c = max(c + g.Shadow.xyz * ws + g.Mid.xyz * wm + g.High.xyz * wh, 0.0);

	if ((g.Counts.x & 2u) != 0u)
	{
		c = lerp(c, SrgbToLinear(SampleLut(LinearToSrgb(c), g)), g.Misc.y);
	}

	return c;
}

float3 Shoulder(float3 c, float shoulder)
{
	if (shoulder <= 0.0)
	{
		return c;
	}

	const float knee = 1.0 - shoulder;
	const float m = max(c.r, max(c.g, c.b));

	if (m <= knee)
	{
		return c;
	}

	const float span = shoulder;
	return c * ((knee + span * (1.0 - exp(-(m - knee) / span))) / m);
}

// A lens flare from a light at Flare[0].xy: a soft core, a faint halo ring, a horizontal
// streak, and tinted ghosts on the line through the frame centre.
float3 LensFlare(float2 pixel, ScreenGradeParams g)
{
	const float2 c = g.Flare[0].xy;
	const float size = g.Flare[0].z;
	const float3 tint = g.Flare[1].rgb * g.Flare[0].w;
	const float2 d = pixel - c;
	const float r = length(d) / size;
	float3 light = tint * (exp(-r * r * 2.0) + 0.25 * exp(-r * 0.8));
	const float ring = (r - 2.4) / 0.25;
	light += tint * float3(0.5, 0.7, 1.0) * 0.12 * exp(-ring * ring);
	const float streak = g.Flare[1].w;

	if (streak > 0.0)
	{
		const float along = abs(d.x) / (size * 12.0 * streak);
		const float across = abs(d.y) / (size * 0.06);
		light += tint * float3(0.7, 0.85, 1.0) * 0.6 * exp(-along - across * across);
	}

	const float2 centre = float2(Constants.OutputSize) * 0.5;
	const float ghosts[4] = { -0.45, 0.35, 0.8, 1.35 };
	const float radii[4] = { 0.5, 0.9, 0.35, 1.4 };
	const float3 colors[4] = { float3(0.4, 1.0, 0.6), float3(1.0, 0.6, 0.3), float3(0.5, 0.6, 1.0), float3(0.9, 0.5, 1.0) };

	for (uint i = 0; i < 4u; ++i)
	{
		const float2 at = c + (centre - c) * (1.0 + ghosts[i]);
		const float gr = length(pixel - at) / (size * radii[i]);
		light += tint * colors[i] * 0.08 * (1.0 - smoothstep(0.7, 1.0, gr));
	}

	return light;
}

// The frame as a low-resolution console picture on a TV: rebuilt from a grid `scale` pixels
// apart, each grid point a bilinear (2x2) average at its centre, blended bilinearly between
// the four nearest points. Soft, never blocky. scale <= 1 is the frame itself.
// `crisp` squares the points up into pixels whose edges are one screen pixel soft.
float3 Fetch(float2 uv, float scale, float crisp)
{
	if (scale <= 1.0)
	{
		return SplitTap(uv);
	}

	const float2 grid = uv / (Constants.InvSize * scale) - 0.5;
	const float2 cell = floor(grid);
	const float2 soft = grid - cell;
	const float2 f = lerp(soft, saturate((soft - 0.5) * scale + 0.5), crisp);
	const float2 step = Constants.InvSize * scale;
	const float2 c00 = (cell + 0.5) * step;
	const float3 a = SplitTap(c00);
	const float3 b = SplitTap(c00 + float2(step.x, 0.0));
	const float3 c = SplitTap(c00 + float2(0.0, step.y));
	const float3 d = SplitTap(c00 + step);
	return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.OutputSize))
	{
		return;
	}

	const ScreenGradeParams g = Grade[0];
	const float4 frame = Source.Load(int3(id.xy, 0));
	const float2 pixel = float2(id.xy) + 0.5;
	float2 uv = pixel * Constants.InvSize;
	const float downscale = g.Misc3.x;
	const float crisp = g.Misc3.z;
	float glass = 1.0;

	// The bulge of a tube: the middle comes forward, the corners round off into the cabinet.
	if (g.Misc4.x > 0.0)
	{
		const float2 inside = max(1.0 - 2.0 * Constants.Bars.yx, 0.01);
		float2 c = (uv * 2.0 - 1.0) / inside;
		c *= 1.0 + g.Misc4.x * float2(0.028, 0.045) * c.yx * c.yx;
		const float2 edge = saturate((1.0 - abs(c)) * inside * 0.5 / (Constants.InvSize * 2.0));
		const float2 corner = max(abs(c) - 0.955, 0.0) / 0.045;
		glass = edge.x * edge.y * saturate((1.0 - length(corner * g.Misc4.x)) * 12.0);
		uv = c * inside * 0.5 + 0.5;

		if (glass <= 0.0)
		{
			Output[id.xy] = float4(0.0, 0.0, 0.0, frame.a);
			return;
		}
	}

	const float2 screen = uv; // On the tube, before anything bends the picture.
	// Retro output: every lookup snaps to the centre of its block, so the frame reads at a
	// console's resolution (the overlays and grain below stay full resolution, like a CRT's).
	const float block = max(g.Misc2.z, 1.0);

	if (block > 1.0)
	{
		uv = (floor(uv / Constants.InvSize / block) + 0.5) * block * Constants.InvSize;
	}
	const float2 bars = Constants.Bars;

	if (uv.y < bars.x || uv.y > 1.0 - bars.x || uv.x < bars.y || uv.x > 1.0 - bars.y)
	{
		Output[id.xy] = float4(0.0, 0.0, 0.0, frame.a);
		return;
	}

	// Shockwaves push the lookup outward around their ring.
	for (uint w = 0; w < min(g.Counts.y, 8u); ++w)
	{
		const float4 ring = g.Shockwaves[w * 2];
		const float strength = g.Shockwaves[w * 2 + 1].x;
		const float2 d = pixel - ring.xy;
		const float r = length(d);
		const float x = (r - ring.z) / max(ring.w, 1.0);

		if (abs(x) < 3.0 && r > 0.5)
		{
			// The derivative of a Gaussian: inward inside the ring, outward outside.
			const float push = -x * exp(-x * x) * strength * ring.w;
			uv += d / r * push * Constants.InvSize;
		}
	}

	float3 color;

	if (Constants.Taps > 1u)
	{
		const float jitter = Jitter(id.xy);
		// Speed streaks only toward the frame's edges: the middle (the road ahead and the
		// car) keeps full detail.
		const float aspect = Constants.InvSize.y / max(Constants.InvSize.x, 1e-6);
		const float2 fromCenter = (uv - Constants.ZoomCenter) * float2(aspect, 1.0);
		const float edge = smoothstep(0.3, 0.85, length(fromCenter));
		const float2 toCenter = (Constants.ZoomCenter - uv) * Constants.ZoomBlur * edge;
		color = 0.0;

		for (uint i = 0; i < Constants.Taps; ++i)
		{
			const float t = (float(i) + jitter) / float(Constants.Taps);
			color += Fetch(uv + Constants.Motion * (t - 0.5) + toCenter * t, downscale, crisp);
		}

		color /= float(Constants.Taps);

		// The sharpen pass below is skipped while blurring; keep it in the sharp middle.
		if (g.Misc2.x > 0.0)
		{
			const float2 px = Constants.InvSize * (crisp > 0.0 ? downscale : 1.0);
			const float3 around = Tap(uv + float2(px.x, 0.0)) + Tap(uv - float2(px.x, 0.0)) + Tap(uv + float2(0.0, px.y)) +
				Tap(uv - float2(0.0, px.y));
			color = max(color + (color - around * 0.25) * g.Misc2.x * (1.0 - edge), 0.0);
		}
	}
	else
	{
		color = Fetch(uv, downscale, crisp);

		if (g.Misc2.x > 0.0)
		{
			const float2 px = Constants.InvSize * (crisp > 0.0 ? downscale : 1.0);
			const float3 around = Tap(uv + float2(px.x, 0.0)) + Tap(uv - float2(px.x, 0.0)) + Tap(uv + float2(0.0, px.y)) +
				Tap(uv - float2(0.0, px.y));
			color = max(color + (color - around * 0.25) * g.Misc2.x, 0.0);
		}
	}

	// Composite video: the colour smears sideways (luma keeps most of its detail) and the
	// whole picture softens a touch.
	if (g.Misc3.y > 0.0)
	{
		const float2 across = float2(Constants.InvSize.x * max(downscale, 1.0) * 1.6, 0.0);
		const float3 side = (Fetch(uv - across, downscale, crisp) + Fetch(uv + across, downscale, crisp)) * 0.5;
		const float3 wide = (side * 2.0 + color) / 3.0;
		const float luma = Luma(color);
		color = max(luma + lerp(color - luma, wide - Luma(wide), g.Misc3.y), 0.0);
		color = lerp(color, wide, g.Misc3.y * 0.2);

		// Where the colour changes, some of it is taken for brightness: dots that creep up the edge.
		if (g.Misc4.y > 0.0)
		{
			const float3 a = Fetch(uv - across * 0.6, downscale, crisp);
			const float3 b = Fetch(uv + across * 0.6, downscale, crisp);
			const float3 edge = (a - Luma(a)) - (b - Luma(b));
			const float2 dot2 = floor(screen / (Constants.InvSize * max(downscale, 1.0)));
			const float phase = (dot2.x + dot2.y + g.Misc2.y) * 3.14159265;
			const float crawl = cos(phase) * length(edge) * g.Misc4.y;
			color = max(color * (1.0 + crawl * 1.4) + float3(0.5, -0.25, 0.4) * crawl * 0.12, 0.0);
		}
	}

	color *= Constants.Gain;

	if ((g.Counts.x & 1u) != 0u)
	{
		color = ColorGrade(color, g);
	}

	// Sparks: additive streaks (the distance to each segment, soft edged).
	for (uint s = 0; s < min(g.Counts.z, 512u); ++s)
	{
		const SparkSegment spark = Sparks[s];
		const float2 a = spark.Points.xy;
		const float2 b = spark.Points.zw;
		const float width = spark.Color.w;
		const float2 lo = min(a, b) - width * 2.0;
		const float2 hi = max(a, b) + width * 2.0;

		if (any(pixel < lo) || any(pixel > hi))
		{
			continue;
		}

		const float2 ab = b - a;
		const float t = saturate(dot(pixel - a, ab) / max(dot(ab, ab), 1e-6));
		const float dist = length(pixel - (a + ab * t));
		color += spark.Color.rgb * (1.0 - smoothstep(width * 0.5, width * 1.5, dist));
	}

	if (g.Flare[0].w > 0.0)
	{
		color += LensFlare(pixel, g);
	}

	color = Shoulder(color, g.Misc.x);

	if (Constants.Vignette > 0.0)
	{
		const float d = length(uv - 0.5) * 1.41421356; // 0 at the centre, 1 in the corners.
		color *= 1.0 - Constants.Vignette * smoothstep(0.25, 1.0, d);
	}

	color = saturate(color);

	if (g.Misc.w > 0.0)
	{
		const uint n = Hash(id.x * 1973u + id.y * 9277u + uint(g.Misc2.y) * 26699u);
		const float grain = (float(n >> 8) / 16777216.0 - 0.5) * g.Misc.w * 0.08;
		color = saturate(color + grain * (0.25 + sqrt(Luma(color))));
	}

	// CRT scanlines: a dark gap between the block rows.
	const float pitch = g.Misc4.z > 0.0 ? g.Misc4.z : max(downscale, 1.0);

	if (g.Misc2.w > 0.0 && (crisp > 0.0 || g.Misc4.z > 0.0))
	{
		// One line of the tube: a beam, wider the brighter it burns, so highlights fill the gaps.
		const float line = frac(screen.y / (Constants.InvSize.y * pitch)) - 0.5;
		const float3 width = lerp(0.24, 0.62, sqrt(saturate(color)));
		const float3 beam = exp(-(line * line) / (width * width));
		color *= lerp(1.0, beam * 1.28, g.Misc2.w);
	}
	else if (g.Misc2.w > 0.0)
	{
		const float row = frac(pixel.y / max(block, 2.0));
		color *= 1.0 - g.Misc2.w * 0.55 * smoothstep(0.55, 1.0, abs(row * 2.0 - 1.0));
	}

	// The phosphor stripes, a triad every three pixels; bright light spills over its neighbours.
	if (g.Misc3.w > 0.0)
	{
		const uint stripe = id.x % 3u;
		const float3 lit = float3(stripe == 0u, stripe == 1u, stripe == 2u);
		const float3 mask = lerp(1.0, 0.45 + lit * 1.65, g.Misc3.w);
		color *= lerp(mask, 1.0, saturate(color * color) * 0.6);
	}

	color *= glass;
	color = 1.0 - (1.0 - color) * (1.0 - saturate(Constants.FlashColor) * Constants.Flash);
	color = lerp(color, Constants.FadeColor, Constants.Fade);
	float3 encoded = LinearToSrgb(color);

	// Reduced colour depth with an ordered (Bayer 4x4) dither, per block.
	if (g.Counts.w > 1u)
	{
		const uint2 cell = uint2(floor(screen / Constants.InvSize / max(block, crisp > 0.0 ? downscale : 1.0))) & 3u;
		const uint bayer[16] = { 0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u };
		const float threshold = (float(bayer[cell.y * 4u + cell.x]) + 0.5) / 16.0;
		const float levels = float(g.Counts.w - 1u);
		encoded = floor(encoded * levels + threshold) / levels;
	}

	Output[id.xy] = float4(saturate(encoded), frame.a);
}
