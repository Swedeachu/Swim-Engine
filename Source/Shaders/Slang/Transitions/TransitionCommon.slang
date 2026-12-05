// Shared part of every screen transition (Engine::ScreenTransition): the two frames, their
// placement on screen, the parameters and the compute entry point. A transition file
// includes this and defines
//
//   float3 Transition(float2 uv, float p)
//
// returning the linear colour at uv (0..1, top-left origin) at progress p (0..1, eased;
// 0 is all From, 1 all To). It reads the frames with SampleFrom / SampleTo (linear light,
// placed by each clip's transform, black where a frame does not cover) and its parameters
// with Param(i) / ParamColor(i), in the order the registry lists them (a colour takes three
// slots). Outside 0 < p < 1 the entry point shows From or To without calling it.
//
// Every file in this folder but this one is a transition: CMake compiles <Name>.slang as
// the runtime program Transition<Name> (see Docs: adding a transition).
#ifndef SWIM_TRANSITION_COMMON_SLANG
#define SWIM_TRANSITION_COMMON_SLANG

#include "Features/FeatureCommon.slang"

struct TransitionParams
{
	uint4 Size;		  // xy: output size; z: frame counter.
	float4 Info;	  // x: progress (eased); y: progress (linear); z: seconds since the start; w: aspect (width / height).
	float4 Params[4]; // The transition's parameters (16 slots).
	// Each frame's placement: screen uv -> frame uv is Matrix (row-major 2x2) * uv + Offset.xy;
	// Offset.z: opacity; Offset.w: screen pixels per picture pixel (edge softening); Crop: kept rectangle (min xy, max xy).
	float4 FromMatrix;
	float4 FromOffset;
	float4 FromCrop;
	float4 ToMatrix;
	float4 ToOffset;
	float4 ToCrop;
};

[[vk::binding(0, 0)]] StructuredBuffer<TransitionParams> Constants;
[[vk::binding(1, 0)]] Texture2D<float4> FromFrame;
[[vk::binding(2, 0)]] Texture2D<float4> ToFrame;
[[vk::binding(3, 0)]] SamplerState LinearClamp;
[[vk::binding(4, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

static TransitionParams Transitions;

static const float TransitionPi = 3.14159265;

float3 TransitionToLinear(float3 c)
{
	c = saturate(c);
	return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float3 TransitionToDisplay(float3 c)
{
	c = saturate(c);
	return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float Param(uint index)
{
	return Transitions.Params[index >> 2][index & 3];
}

float3 ParamColor(uint index)
{
	return float3(Param(index), Param(index + 1), Param(index + 2));
}

float2 TransitionSize()
{
	return float2(Transitions.Size.xy);
}

float TransitionAspect()
{
	return Transitions.Info.w;
}

// Seconds since the transition began (for animated noise).
float TransitionTime()
{
	return Transitions.Info.z;
}

// A frame placed by its transform: linear colour, black outside its (cropped) rectangle with
// a one-pixel soft edge, times its opacity.
float3 TransitionPlace(Texture2D<float4> frame, float4 m, float4 offset, float4 crop, float2 uv)
{
	const float2 q = float2(dot(m.xy, uv), dot(m.zw, uv)) + offset.xy;
	const float2 pixels = TransitionSize() * offset.w;
	const float2 inside = min(q - crop.xy, crop.zw - q) * pixels;
	const float cover = saturate(min(inside.x, inside.y) + 0.5);

	if (cover <= 0.0)
	{
		return 0.0;
	}

	return TransitionToLinear(frame.SampleLevel(LinearClamp, q, 0.0).rgb) * (cover * offset.z);
}

float3 SampleFrom(float2 uv)
{
	return TransitionPlace(FromFrame, Transitions.FromMatrix, Transitions.FromOffset, Transitions.FromCrop, uv);
}

float3 SampleTo(float2 uv)
{
	return TransitionPlace(ToFrame, Transitions.ToMatrix, Transitions.ToOffset, Transitions.ToCrop, uv);
}

// --- Helpers ------------------------------------------------------------------------------

float TransitionLuminance(float3 c)
{
	return FeatureLuminance(c);
}

float TransitionHash(float2 p)
{
	return FeatureHash01(asuint(p.x * 1597.0 + 0.5) * 73856093u ^ asuint(p.y * 3571.0 + 0.5) * 19349663u);
}

float TransitionHash(uint a, uint b)
{
	return FeatureHash01(a * 73856093u ^ b * 19349663u ^ 0x9e3779b9u);
}

// Smooth value noise in 0..1.
float TransitionNoise(float2 p)
{
	const float2 cell = floor(p);
	const float2 f = p - cell;
	const float2 s = f * f * (3.0 - 2.0 * f);
	const int2 c = int2(cell);
	const float a = TransitionHash(uint(c.x), uint(c.y));
	const float b = TransitionHash(uint(c.x + 1), uint(c.y));
	const float d = TransitionHash(uint(c.x), uint(c.y + 1));
	const float e = TransitionHash(uint(c.x + 1), uint(c.y + 1));
	return lerp(lerp(a, b, s.x), lerp(d, e, s.x), s.y);
}

float TransitionEaseInOut(float x)
{
	x = saturate(x);
	return x < 0.5 ? 4.0 * x * x * x : 1.0 - pow(-2.0 * x + 2.0, 3.0) * 0.5;
}

float TransitionEaseInExpo(float x)
{
	return x <= 0.0 ? 0.0 : pow(2.0, 10.0 * saturate(x) - 10.0);
}

float TransitionEaseOutExpo(float x)
{
	return x >= 1.0 ? 1.0 : 1.0 - pow(2.0, -10.0 * saturate(x));
}

// Mirror-repeats a uv outside 0..1 (zooms and spins that uncover the edges).
float2 TransitionMirror(float2 q)
{
	const float2 f = q - 2.0 * floor(q * 0.5);
	return select(f < 1.0, f, 2.0 - f);
}

// A pan curve: slow out of rest, fastest at the middle, settling at the end (0..1).
float TransitionPanCurve(float x)
{
	x = saturate(x);
	return x < 0.5 ? 0.5 * TransitionEaseInExpo(2.0 * x) : 0.5 + 0.5 * TransitionEaseOutExpo(2.0 * x - 1.0);
}

// Its speed (derivative), by a central difference.
float TransitionPanSpeed(float x)
{
	const float e = 0.01;
	return (TransitionPanCurve(x + e) - TransitionPanCurve(x - e)) / (2.0 * e);
}

// A uv rotated by angle (radians) about centre, in square (aspect-corrected) space.
float2 TransitionRotate(float2 uv, float2 centre, float angle)
{
	const float aspect = TransitionAspect();
	float2 d = (uv - centre) * float2(aspect, 1.0);
	const float s = sin(angle);
	const float c = cos(angle);
	d = float2(c * d.x - s * d.y, s * d.x + c * d.y);
	return centre + d / float2(aspect, 1.0);
}

// One output pixel in uv-height units (anti-aliased edges are about this wide).
float TransitionPixel()
{
	return 1.0 / max(float(Transitions.Size.y), 1.0);
}

// Square (aspect-corrected) space: the screen centre at 0, the height spanning -0.5..0.5.
float2 TransitionSquare(float2 uv)
{
	return (uv - 0.5) * float2(TransitionAspect(), 1.0);
}

float2 TransitionFromSquare(float2 s)
{
	return s / float2(TransitionAspect(), 1.0) + 0.5;
}

// Coverage (1 inside, 0 outside) of a signed distance in uv-height units (negative inside),
// with a feather `soft` wide and never less than about a pixel, so edges never alias.
float TransitionCoverage(float d, float soft)
{
	const float w = max(soft, TransitionPixel() * 1.5);
	return smoothstep(0.0, 1.0, saturate(0.5 - d / w));
}

// Per-pixel, per-frame jitter in 0..1 for blur taps (turns banding into fine noise).
float TransitionJitter(float2 uv)
{
	return FeatureGradientNoise(uv * TransitionSize(), Transitions.Size.z);
}

// Tap i of n spread evenly over the unit disk (golden-angle spiral), rotated by jitter.
float2 TransitionDisk(int i, int n, float jitter)
{
	const float r = sqrt((float(i) + 0.5) / float(n));
	const float a = float(i) * 2.39996323 + jitter * 6.2831853;
	return r * float2(cos(a), sin(a));
}

// Fractal value noise (octaves of TransitionNoise) in about 0..1.
float TransitionFbm(float2 p, int octaves)
{
	float sum = 0.0;
	float amp = 0.5;
	float norm = 0.0;

	for (int i = 0; i < octaves; ++i)
	{
		sum += TransitionNoise(p) * amp;
		norm += amp;
		p = float2(p.x * 1.6 - p.y * 1.2, p.x * 1.2 + p.y * 1.6) + 17.3;
		amp *= 0.5;
	}

	return sum / norm;
}

// Rolls highlights above knee off towards 1 instead of clipping them (light that adds up).
float3 TransitionRollOff(float3 c, float knee)
{
	const float peak = max(max(c.r, c.g), c.b);

	if (peak <= knee)
	{
		return c;
	}

	const float room = 1.0 - knee;
	const float mapped = knee + (peak - knee) / (1.0 + (peak - knee) / room);
	// Very hot light also desaturates towards white, as film does.
	const float3 scaled = c * (mapped / peak);
	const float burn = saturate((peak - 1.0) / 4.0);
	return lerp(scaled, mapped, burn);
}

// 3D cards. The eye sits at the origin looking down +z at the screen, a plane at z = focal
// that the frame fills exactly in square space (focal = 0.5 / tan(fov / 2)). The ray
// through screen point s meets the plane origin + x * u + y * v (u, v unit and
// perpendicular) at (x, y), distance t along the ray (t = 1 on the screen plane; t <= 0:
// no hit), and w: the cosine between the ray and the plane's normal (0: edge-on).
float4 TransitionPlaneHit(float2 s, float focal, float3 origin, float3 u, float3 v)
{
	const float3 ray = float3(s, focal);
	const float3 n = cross(u, v);
	const float denom = dot(ray, n);

	if (abs(denom) < 1e-6)
	{
		return float4(0.0, 0.0, -1.0, 0.0);
	}

	const float t = dot(origin, n) / denom;
	const float3 h = ray * t - origin;
	return float4(dot(h, u), dot(h, v), t, abs(denom) / length(ray));
}

// Feathered coverage of a card rectangle (half extents) at a plane hit, about a pixel wide on
// screen whatever the card's depth and angle.
float TransitionCardCoverage(float4 hit, float2 halfSize)
{
	if (hit.z <= 0.0)
	{
		return 0.0;
	}

	const float2 outside = abs(hit.xy) - halfSize;
	// Plane units -> screen units: nearer cards are larger; turned ones are squashed along u.
	const float d = max(outside.x * max(hit.w, 0.05), outside.y) / hit.z;
	return TransitionCoverage(d, 0.0);
}

float3 TransitionSample(float2 uv, bool to)
{
	return to ? SampleTo(uv) : SampleFrom(uv);
}

float TransitionEaseInCubic(float x)
{
	x = saturate(x);
	return x * x * x;
}

// Ease out with an overshoot (back 0: a plain cubic ease out; 1: about 10% past the end).
float TransitionEaseOutBack(float x, float back)
{
	x = saturate(x) - 1.0;
	const float k = back * 10.0 / 6.0;
	return 1.0 + (k + 1.0) * x * x * x + k * x * x;
}

// Elastic ease out: overshoots and rings `bounces` times, decaying, exactly 1 at x = 1.
float TransitionEaseOutElastic(float x, float bounces, float damping)
{
	x = saturate(x);
	return 1.0 - exp(-damping * x) * cos(bounces * 2.0 * TransitionPi * x) * (1.0 - x);
}

// Smooth signed noise in -1..1 along t (shakes); seed picks an independent channel.
float TransitionShake(float t, float seed)
{
	return (TransitionNoise(float2(t, seed * 13.7)) - 0.5) * 2.0;
}

// --- Edit pack: beat-cut camera moves ----------------------------------------------------
// A move is a virtual camera over the picture, described at any time t (progress units;
// From before the cut at 0.5, To after it). The renderer integrates the camera over a
// shutter, so every motion (zoom, roll, pan, shake, tilt) gets matching motion blur, and
// the taps that straddle the cut blend the two shots exactly where the beat lands.

struct EditShot
{
	float Scale;   // Magnification (1: the frame as is).
	float Angle;   // Camera roll, radians.
	float2 Offset; // Camera pan, square units (the picture moves the other way).
	float2 Tilt;   // Camera yaw (x) and pitch (y), radians: a perspective tilt.
	float Bulge;   // Barrel bulge 0..1 (the centre magnified by 1 / (1 - Bulge)).
	float Split;   // RGB split: red magnified by 1 + Split, blue by 1 - Split.
	float2 Tear;   // Slice tear: x: largest sideways shift (square units); y: share of bands torn.
	float3 Stretch; // xy: unit axis; z: the picture stretched by 1 + z along it (negative: squashed).
	float3 Tint;    // Light and colour: the picture times this (1: unchanged).
	int Side;       // Which shot: -1 by time (From before 0.5), 0 From, 1 To.
};

EditShot EditShotIdentity()
{
	EditShot s;
	s.Scale = 1.0;
	s.Angle = 0.0;
	s.Offset = 0.0;
	s.Tilt = 0.0;
	s.Bulge = 0.0;
	s.Split = 0.0;
	s.Tear = 0.0;
	s.Stretch = float3(1.0, 0.0, 0.0);
	s.Tint = 1.0;
	s.Side = -1;
	return s;
}

// Zoom by scale about a centre (uv) instead of the frame's middle.
void EditZoomAbout(inout EditShot shot, float scale, float2 centre)
{
	const float2 c = TransitionSquare(centre);
	shot.Scale *= scale;
	shot.Offset += c * (1.0 - 1.0 / scale);
}

interface IEditCamera
{
	EditShot Shot(float t);
};

// Square-space point the camera sees at uv (unmirrored), for one colour channel's scale.
float2 EditShotPoint(float2 uv, EditShot shot, float channelScale)
{
	float2 s = TransitionSquare(uv);

	if (shot.Bulge != 0.0)
	{
		const float rmax = length(float2(TransitionAspect(), 1.0)) * 0.5;
		const float r = saturate(length(s) / rmax);
		s *= lerp(1.0, r * (2.0 - r), saturate(shot.Bulge));
	}

	if (shot.Tilt.x != 0.0 || shot.Tilt.y != 0.0)
	{
		// The view ray turned by the camera's yaw and pitch, back onto the picture plane.
		const float focal = 1.2;
		float3 ray = float3(s, focal);
		const float cy = cos(shot.Tilt.x);
		const float sy = sin(shot.Tilt.x);
		ray = float3(cy * ray.x + sy * ray.z, ray.y, -sy * ray.x + cy * ray.z);
		const float cp = cos(shot.Tilt.y);
		const float sp = sin(shot.Tilt.y);
		ray = float3(ray.x, cp * ray.y - sp * ray.z, sp * ray.y + cp * ray.z);
		s = ray.xy * (focal / max(ray.z, 0.05));
	}

	if (shot.Tear.y > 0.0)
	{
		// Bands re-rolled 24 times a second.
		const uint seed = uint(TransitionTime() * 24.0) * 7919u + 7u;
		const float band = floor(uv.y * 28.0);

		if (TransitionHash(uint(band) + 31u, seed) < shot.Tear.y)
		{
			s.x += shot.Tear.x * (TransitionHash(uint(band) * 3u + 5u, seed) - 0.5) * 2.0;
		}
	}

	const float c = cos(-shot.Angle);
	const float sn = sin(-shot.Angle);
	s = float2(c * s.x - sn * s.y, sn * s.x + c * s.y);

	if (shot.Stretch.z != 0.0)
	{
		const float2 axis = shot.Stretch.xy;
		s += axis * dot(s, axis) * (1.0 / max(1.0 + shot.Stretch.z, 0.05) - 1.0);
	}

	return s / (shot.Scale * channelScale) + shot.Offset;
}

float3 EditShotSample(float2 uv, EditShot shot, bool to)
{
	to = shot.Side < 0 ? to : shot.Side == 1;

	if (shot.Split <= 0.0)
	{
		return TransitionSample(TransitionMirror(TransitionFromSquare(EditShotPoint(uv, shot, 1.0))), to) * shot.Tint;
	}

	float3 c;
	c.r = TransitionSample(TransitionMirror(TransitionFromSquare(EditShotPoint(uv, shot, 1.0 + shot.Split))), to).r;
	c.g = TransitionSample(TransitionMirror(TransitionFromSquare(EditShotPoint(uv, shot, 1.0))), to).g;
	c.b = TransitionSample(TransitionMirror(TransitionFromSquare(EditShotPoint(uv, shot, 1.0 - shot.Split))), to).b;
	return c * shot.Tint;
}

static const int EditTaps = 18;

// The camera's picture at progress p, integrated over `shutter` (progress units). With a
// channel delay, red sees the move that much earlier and blue that much later (progress
// units), so the colours arrive one after another.
float3 EditRenderDelayed<C : IEditCamera>(C camera, float2 uv, float p, float shutter, float delay)
{
	const float t0 = p - shutter * 0.5;
	const float t1 = p + shutter * 0.5;

	if (delay == 0.0)
	{
		const EditShot a = camera.Shot(t0);
		const EditShot b = camera.Shot(t1);
		// How far this pixel's picture point travels over the shutter, in output pixels.
		const float travel = length(EditShotPoint(uv, a, 1.0) - EditShotPoint(uv, b, 1.0)) * max(a.Scale, b.Scale) * TransitionSize().y;
		const bool still = travel < 0.5 && all(abs(a.Tint - b.Tint) < 0.01) && a.Side == b.Side;

		if (shutter <= 0.0 || (still && (t0 >= 0.5) == (t1 >= 0.5)))
		{
			return EditShotSample(uv, camera.Shot(p), p >= 0.5);
		}
	}

	const float jitter = TransitionJitter(uv);
	float3 sum = 0.0;

	for (int i = 0; i < EditTaps; ++i)
	{
		const float k = (float(i) + jitter) / float(EditTaps);
		const int channel = i % 3;
		const float t = lerp(t0, t1, k) + (float(channel) - 1.0) * delay;
		const EditShot shot = camera.Shot(t);
		const bool to = t >= 0.5;

		if (shot.Split <= 0.0 && delay == 0.0)
		{
			sum += EditShotSample(uv, shot, to);
			continue;
		}

		// With a split or a delay, each tap reads one channel (in turn) at its own place.
		const float scale = channel == 0 ? 1.0 + shot.Split : (channel == 1 ? 1.0 : 1.0 - shot.Split);
		const bool side = shot.Side < 0 ? to : shot.Side == 1;
		const float3 c = TransitionSample(TransitionMirror(TransitionFromSquare(EditShotPoint(uv, shot, scale))), side) * shot.Tint;
		sum[channel] += c[channel] * 3.0;
	}

	return sum / float(EditTaps);
}

float3 EditRender<C : IEditCamera>(C camera, float2 uv, float p, float shutter)
{
	return EditRenderDelayed(camera, uv, p, shutter, 0.0);
}

// One frame along a direction (unit), in square units: how far a swipe travels.
float EditFrameAlong(float2 dir)
{
	return abs(dir.x) * TransitionAspect() + abs(dir.y);
}

// Direction n of 8 (0: towards the right, counting clockwise in 45 degree steps), unit.
float2 EditDirection8(float n)
{
	const float a = round(n) * (TransitionPi * 0.25);
	return float2(cos(a), sin(a));
}

// A swipe's progress: 0..1, accelerating into the cut (0.5 at t = 0.5, fastest there) and
// settling after it; power sets how sharp (the speed at the cut is `power`).
float EditSwipeCurve(float t, float power)
{
	t = saturate(t);
	return t < 0.5 ? 0.5 * pow(2.0 * t, power) : 1.0 - 0.5 * pow(2.0 - 2.0 * t, power);
}

// A bloom of the bright parts of From / To (no camera move) around uv: 12 taps over a disk.
float3 EditBloom(float2 uv, float radius, float threshold, bool to)
{
	const float jitter = TransitionJitter(uv);
	const float2 r = float2(radius / TransitionAspect(), radius);
	float3 glow = 0.0;

	for (int i = 0; i < 12; ++i)
	{
		const float3 c = TransitionSample(TransitionMirror(uv + TransitionDisk(i, 12, jitter) * r), to);
		const float l = TransitionLuminance(c);
		glow += c * (max(l - threshold, 0.0) / max(l, 1e-3));
	}

	return glow / 12.0;
}

float3 Transition(float2 uv, float p);

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	Transitions = Constants[0];

	if (id.x >= Transitions.Size.x || id.y >= Transitions.Size.y)
	{
		return;
	}

	const float2 uv = (float2(id.xy) + 0.5) / TransitionSize();
	const float p = Transitions.Info.x;
	const float3 color = p <= 0.0 ? SampleFrom(uv) : p >= 1.0 ? SampleTo(uv) : Transition(uv, p);
	// Dithered back to 8 bits so soft gradients (dissolves, leaks) do not band.
	const float dither = (FeatureGradientNoise(float2(id.xy), Transitions.Size.z) - 0.5) / 255.0;
	Output[id.xy] = float4(saturate(TransitionToDisplay(max(color, 0.0)) + dither), 1.0);
}

#endif
