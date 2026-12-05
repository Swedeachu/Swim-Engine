#include "Engine/Systems/ShaderLab/ShaderLabSources.h"

// The lab's include and templates, embedded so a host needs no shader source folder.

namespace Engine::ShaderLabSources
{

	std::string_view Include()
	{
		static const char* const text =
			R"lab(// ShaderLab.slang: the lab's authoring API. Written by the engine into the lab's include
// folder; a lab shader starts with #include "ShaderLab.slang" and defines:
//   struct Params { [Param("id", "Label", min, max, default)] float x; ... };
//   screen:  float4 Screen(LabPixel p)    rgb: the new colour (linear), a: how much of it
//   volume:  LabMedium Volume(LabPoint p) density, albedo and emission at a point
//   object:  float4 Surface(LabSurface s) rgb and coverage on the surfaces inside the shape
// Parameter annotations: Param (float, int, uint, float2..4), Color (float3/4), Toggle
// (bool, int, uint), Choice (int, uint; "A|B|C"), Image (uint: sample with LabImage), Alias
// (an earlier id). Ids are stable: saved values and keys use them.

[__AttributeUsage(_AttributeTargets.Var)]
struct ParamAttribute
{
	string id;
	string label;
	float min;
	float max;
	float value;
};

[__AttributeUsage(_AttributeTargets.Var)]
struct ColorAttribute
{
	string id;
	string label;
	float r;
	float g;
	float b;
};

[__AttributeUsage(_AttributeTargets.Var)]
struct ToggleAttribute
{
	string id;
	string label;
	float value;
};

[__AttributeUsage(_AttributeTargets.Var)]
struct ChoiceAttribute
{
	string id;
	string label;
	string options;
	float value;
};

[__AttributeUsage(_AttributeTargets.Var)]
struct ImageAttribute
{
	string id;
	string label;
};

[__AttributeUsage(_AttributeTargets.Var)]
struct AliasAttribute
{
	string id;
};

#ifndef LAB_KIND
#define LAB_KIND 0
#endif

// Render mask layers (LabPixel.mask): which kind of geometry covers a pixel.
static const uint LAB_MASK_WORLD = 0;
static const uint LAB_MASK_VIEWMODEL = 1;
static const uint LAB_MASK_ENTITY = 2;
static const uint LAB_MASK_PLAYER = 3;
static const uint LAB_MASK_PROJECTILE = 4;
static const uint LAB_MASK_EMISSIVE = 5;
static const uint LAB_MASK_TERRAIN = 6;
static const uint LAB_MASK_CUSTOM = 7;
static const uint LAB_MASK_SKY = 8;

struct LabFrameData
{
	float4x4 InvViewProjection;
	float4x4 ViewProjection;
	float4x4 PrevViewProjection;
	float4x4 ToObject;	 // World to the unit shape.
	float4x4 FromObject; // The unit shape to world.
	float4 Camera;		 // xyz position, w: sequence seconds.
	float4 Sun;			 // xyz toward the sun.
	float4 SunColor;
	float4 Viewport; // width, height, 1 / width, 1 / height.
	float4 Clip;	 // Seconds since the clip's start, progress 0..1, opacity, frame.
	uint4 Info;		 // Shape (0 box, 1 sphere), step budget, mask (1 when there is one), mask layers (0: all).
	uint4 Images[4]; // Per slot: first texel in LabImages, width, height.
};

StructuredBuffer<LabFrameData> LabFrame;
StructuredBuffer<Params> LabParams;
StructuredBuffer<uint> LabImages; // RGBA8 texels.
Texture2D<float4> LabSource;
Texture2D<float> LabDepth;
Texture2D<uint> LabMask;
SamplerState LabLinear;
#if LAB_KIND == 0
[[vk::image_format("rgba8")]] RWTexture2D<float4> LabOutput;
#else
[[vk::image_format("rgba16f")]] RWTexture2D<float4> LabOutput;
#endif

// The parameters (Params) of this instance.
Params LabParam()
{
	return LabParams[0];
}

float LabTime()
{
	return LabFrame[0].Clip.x;
}

float LabProgress()
{
	return LabFrame[0].Clip.y;
}

float2 LabResolution()
{
	return LabFrame[0].Viewport.xy;
}

// ---- Noise and helpers ----

uint LabHashU(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

float LabHash(float3 p)
{
	const int3 i = int3(floor(p));
	return float(LabHashU(uint(i.x) * 73856093u ^ LabHashU(uint(i.y) * 19349663u ^ LabHashU(uint(i.z) * 83492791u)))) / 4294967296.0;
}

float LabHash(float2 p)
{
	return LabHash(float3(p, 0.0));
}

// Value noise, 0..1.
float LabNoise(float3 p)
{
	const float3 i = floor(p);
	const float3 f = p - i;
	const float3 u = f * f * (3.0 - 2.0 * f);
	const float a = lerp(LabHash(i), LabHash(i + float3(1, 0, 0)), u.x);
	const float b = lerp(LabHash(i + float3(0, 1, 0)), LabHash(i + float3(1, 1, 0)), u.x);
	const float c = lerp(LabHash(i + float3(0, 0, 1)), LabHash(i + float3(1, 0, 1)), u.x);
	const float d = lerp(LabHash(i + float3(0, 1, 1)), LabHash(i + float3(1, 1, 1)), u.x);
	return lerp(lerp(a, b, u.y), lerp(c, d, u.y), u.z);
}

float LabNoise(float2 p)
{
	return LabNoise(float3(p, 0.0));
}

// Fractal noise, 0..1 (octaves up to 8).
float LabFbm(float3 p, int octaves)
{
	float sum = 0.0;
	float amplitude = 0.5;
	float total = 0.0;

	for (int i = 0; i < clamp(octaves, 1, 8); ++i)
	{
		sum += LabNoise(p) * amplitude;
		total += amplitude;
		p = p * 2.03 + 17.1;
		amplitude *= 0.5;
	}

	return sum / total;
}

float LabFbm(float2 p, int octaves)
{
	return LabFbm(float3(p, 0.0), octaves);
}

float LabLuma(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float3 LabSrgbToLinear(float3 c)
{
	c = saturate(c);
	return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float3 LabLinearToSrgb(float3 c)
{
	c = saturate(c);
	return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}
)lab"
			R"lab(
// ---- The frame ----

// The frame's colour at uv, linear (screen shaders see the finished, display-referred frame;
// volumes and objects the scene's HDR light).
float3 LabColor(float2 uv)
{
	const float3 c = LabSource.SampleLevel(LabLinear, uv, 0.0).rgb;
#if LAB_KIND == 0
	return LabSrgbToLinear(c);
#else
	return c;
#endif
}

float LabDepthAt(float2 uv)
{
	const float2 size = LabFrame[0].Viewport.xy;
	return LabDepth.Load(int3(clamp(int2(uv * size), int2(0, 0), int2(size) - 1), 0));
}

bool LabIsSky(float2 uv)
{
	return LabDepthAt(uv) <= 0.0;
}

// The world point a uv and reverse-Z depth show (depth 0: far along the view ray).
float3 LabWorldAt(float2 uv, float depth)
{
	const float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, max(depth, 1e-7), 1.0);
	const float4 world = mul(LabFrame[0].InvViewProjection, clip);
	return world.xyz / world.w;
}

float3 LabWorld(float2 uv)
{
	return LabWorldAt(uv, LabDepthAt(uv));
}

// The view ray through uv (normalized, world space).
float3 LabRay(float2 uv)
{
	return normalize(LabWorldAt(uv, 1.0) - LabFrame[0].Camera.xyz);
}

// Screen motion of the scene point at uv since last frame (uv units; the camera's motion).
float2 LabVelocity(float2 uv)
{
	const float3 world = LabWorld(uv);
	const float4 previous = mul(LabFrame[0].PrevViewProjection, float4(world, 1.0));

	if (previous.w <= 1e-6)
	{
		return float2(0.0, 0.0);
	}

	const float2 before = float2(previous.x / previous.w * 0.5 + 0.5, 0.5 - previous.y / previous.w * 0.5);
	return uv - before;
}

// The surface normal at uv, from the depth around it (world space).
float3 LabNormal(float2 uv)
{
	const float2 px = LabFrame[0].Viewport.zw;
	const float3 c = LabWorld(uv);
	const float3 r = LabWorld(uv + float2(px.x, 0.0));
	const float3 l = LabWorld(uv - float2(px.x, 0.0));
	const float3 d = LabWorld(uv + float2(0.0, px.y));
	const float3 u = LabWorld(uv - float2(0.0, px.y));
	const float3 dx = length(r - c) < length(c - l) ? r - c : c - l;
	const float3 dy = length(d - c) < length(c - u) ? d - c : c - u;
	const float3 n = cross(dy, dx);
	return dot(n, n) > 1e-20 ? normalize(n) : float3(0.0, 1.0, 0.0);
}

// The render mask layer at uv (LAB_MASK_*): LAB_MASK_WORLD when the host has no mask.
uint LabMaskAt(float2 uv)
{
	if (LabFrame[0].Info.z == 0u)
	{
		return LabDepthAt(uv) <= 0.0 ? LAB_MASK_SKY : LAB_MASK_WORLD;
	}

	const float2 size = LabFrame[0].Viewport.xy;
	return LabMask.Load(int3(clamp(int2(uv * size), int2(0, 0), int2(size) - 1), 0));
}

// An image parameter's texel colour at uv (wrapped, bilinear, linear RGBA).
float4 LabImage(uint slot, float2 uv)
{
	const uint4 image = LabFrame[0].Images[min(slot, 3u)];

	if (image.y == 0u || image.z == 0u)
	{
		return float4(1.0, 1.0, 1.0, 1.0);
	}

	const float2 p = frac(uv) * float2(image.yz) - 0.5;
	const int2 i = int2(floor(p));
	const float2 f = p - float2(i);
	float4 texel[4];

	for (int k = 0; k < 4; ++k)
	{
		const int2 at = (i + int2(k & 1, k >> 1) + int2(image.yz)) % int2(image.yz);
		const uint packed = LabImages[image.x + uint(at.y) * image.y + uint(at.x)];
		const float4 c = float4(packed & 255u, (packed >> 8) & 255u, (packed >> 16) & 255u, packed >> 24) / 255.0;
		texel[k] = float4(LabSrgbToLinear(c.rgb), c.a);
	}

	return lerp(lerp(texel[0], texel[1], f.x), lerp(texel[2], texel[3], f.x), f.y);
}

// Whether the instance applies at uv (its mask layers).
bool LabMasked(float2 uv)
{
	const uint layers = LabFrame[0].Info.w;
	return layers != 0u && ((layers >> LabMaskAt(uv)) & 1u) == 0u;
}

// Henyey-Greenstein phase (g: -1 back, 0 even, 1 forward scattering).
float LabPhase(float cosTheta, float g)
{
	const float g2 = g * g;
	return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4), 1.5));
}

struct LabPixel
{
	float2 uv;
	uint2 pixel;
	float3 color; // Linear.
	float depth;  // Reverse-Z; 0 = sky.
	bool sky;
	uint mask;
	float time;		// Seconds since the clip's start.
	float progress; // 0..1 over the clip.
};

struct LabPoint
{
	float3 world;
	float3 local; // In the unit shape (-1..1).
	float3 ray;	  // The view ray (world).
	float distance;
	float time;
	float progress;
};

struct LabMedium
{
	float density; // Extinction per world unit.
	float3 albedo; // Scattered light colour.
	float3 emission;
};

struct LabSurface
{
	float2 uv;
	float3 world;
	float3 local; // In the unit shape (-1..1).
	float3 normal;
	float3 view; // Toward the camera.
	float3 color;
	uint mask;
	float time;
	float progress;
};

float2 LabUv(uint2 pixel)
{
	return (float2(pixel) + 0.5) * LabFrame[0].Viewport.zw;
}

// Where the view ray enters and leaves the unit shape (t in world units; x > y: missed).
float2 LabShapeHit(float3 origin, float3 direction)
{
	const float3 o = mul(LabFrame[0].ToObject, float4(origin, 1.0)).xyz;
	const float3 d = mul(LabFrame[0].ToObject, float4(direction, 0.0)).xyz;

	if (LabFrame[0].Info.x == 1u)
	{
		const float a = dot(d, d);
		const float b = dot(o, d);
		const float c = dot(o, o) - 1.0;
		const float h = b * b - a * c;

		if (h < 0.0 || a <= 0.0)
		{
			return float2(1.0, 0.0);
		}

		const float s = sqrt(h);
		return float2((-b - s) / a, (-b + s) / a);
	}

	const float3 inv = 1.0 / select(abs(d) < 1e-8, float3(1e-8, 1e-8, 1e-8), d);
	const float3 t0 = (-1.0 - o) * inv;
	const float3 t1 = (1.0 - o) * inv;
	const float3 lo = min(t0, t1);
	const float3 hi = max(t0, t1);
	return float2(max(max(lo.x, lo.y), lo.z), min(min(hi.x, hi.y), hi.z));
}

bool LabInside(float3 world)
{
	const float3 p = mul(LabFrame[0].ToObject, float4(world, 1.0)).xyz;
	return LabFrame[0].Info.x == 1u ? dot(p, p) <= 1.0 : all(abs(p) <= 1.0);
}

#if LAB_KIND == 0

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(float2(id.xy) >= LabFrame[0].Viewport.xy))
	{
		return;
	}

	LabPixel p;
	p.uv = LabUv(id.xy);
	p.pixel = id.xy;
	p.color = LabColor(p.uv);
	p.depth = LabDepthAt(p.uv);
	p.sky = p.depth <= 0.0;
	p.mask = LabMaskAt(p.uv);
	p.time = LabFrame[0].Clip.x;
	p.progress = LabFrame[0].Clip.y;
	float3 color = p.color;

	if (!LabMasked(p.uv))
	{
		const float4 result = Screen(p);
		const float amount = saturate(result.a) * LabFrame[0].Clip.z;
		color = lerp(color, max(result.rgb, 0.0), amount);
	}

	LabOutput[id.xy] = float4(LabLinearToSrgb(color), 1.0);
}

#elif LAB_KIND == 1

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(float2(id.xy) >= LabFrame[0].Viewport.xy))
	{
		return;
	}

	const float2 uv = LabUv(id.xy);
	const float4 scene = LabSource.Load(int3(id.xy, 0));
	const float3 origin = LabFrame[0].Camera.xyz;
	const float3 ray = LabRay(uv);
	float2 span = LabShapeHit(origin, ray);
	span.x = max(span.x, 0.0);

	if (LabFrame[0].Clip.z > 0.0 && !LabMasked(uv))
	{
		const float depth = LabDepthAt(uv);

		if (depth > 0.0)
		{
			span.y = min(span.y, length(LabWorldAt(uv, depth) - origin));
		}
	}
	else
	{
		span = float2(1.0, 0.0);
	}

	if (span.x >= span.y)
	{
		LabOutput[id.xy] = scene;
		return;
	}

	// A step budget caps every ray, whatever the shader does.
	const uint steps = clamp(LabFrame[0].Info.y, 1u, 256u);
	const float dt = (span.y - span.x) / float(steps);
	const float jitter = LabHash(float3(float2(id.xy), LabFrame[0].Clip.w));
	const float3 sun = normalize(LabFrame[0].Sun.xyz);
	const float phase = LabPhase(dot(ray, sun), 0.3);
	float3 light = 0.0;
	float transmittance = 1.0;

	for (uint i = 0; i < steps && transmittance > 0.01; ++i)
	{
		LabPoint p;
		p.distance = span.x + (float(i) + jitter) * dt;
		p.world = origin + ray * p.distance;
		p.local = mul(LabFrame[0].ToObject, float4(p.world, 1.0)).xyz;
		p.ray = ray;
		p.time = LabFrame[0].Clip.x;
		p.progress = LabFrame[0].Clip.y;
		const LabMedium m = Volume(p);
		const float density = max(m.density, 0.0) * LabFrame[0].Clip.z;

		if (density <= 0.0 && all(m.emission <= 0.0))
		{
			continue;
		}

		const float3 lit = m.albedo * (LabFrame[0].SunColor.rgb * phase * 4.0 + 0.15) * density + max(m.emission, 0.0);
		const float absorbed = exp(-density * dt);
		light += transmittance * lit * dt;
		transmittance *= absorbed;
	}

	LabOutput[id.xy] = float4(scene.rgb * transmittance + light, scene.a);
}

#else

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(float2(id.xy) >= LabFrame[0].Viewport.xy))
	{
		return;
	}

	const float2 uv = LabUv(id.xy);
	const float4 scene = LabSource.Load(int3(id.xy, 0));
	const float depth = LabDepthAt(uv);
	const float3 world = LabWorldAt(uv, depth);

	if (depth <= 0.0 || LabMasked(uv) || !LabInside(world))
	{
		LabOutput[id.xy] = scene;
		return;
	}

	LabSurface s;
	s.uv = uv;
	s.world = world;
	s.local = mul(LabFrame[0].ToObject, float4(world, 1.0)).xyz;
	s.normal = LabNormal(uv);
	s.view = normalize(LabFrame[0].Camera.xyz - world);
	s.color = scene.rgb;
	s.mask = LabMaskAt(uv);
	s.time = LabFrame[0].Clip.x;
	s.progress = LabFrame[0].Clip.y;
	const float4 result = Surface(s);
	const float amount = saturate(result.a) * LabFrame[0].Clip.z;
	LabOutput[id.xy] = float4(lerp(scene.rgb, max(result.rgb, 0.0), amount), scene.a);
}

#endif
)lab";
		return text;
	}

	std::span<const Template> Templates()
	{
		static const Template templates[] = {
			{ "screen-basic", "Colour Look", Swim::Replay::ShaderKind::Screen, "A tint and contrast look over the finished frame.",
				R"lab(#include "ShaderLab.slang"

// A screen look: the finished frame in, a new colour out.
struct Params
{
	[Param("amount", "Amount", 0, 1, 1)] float amount;
	[Color("tint", "Tint", 1, 0.85, 0.7)] float3 tint;
	[Param("contrast", "Contrast", 0, 2, 1.1)] float contrast;
};

float4 Screen(LabPixel p)
{
	const Params k = LabParam();
	const float luma = LabLuma(p.color);
	const float3 graded = max((p.color - luma) * 1.0 + luma, 0.0) * k.tint;
	const float3 contrasted = 0.18 * pow(max(graded / 0.18, 0.0), k.contrast);
	return float4(contrasted, k.amount);
}
)lab" },
			{ "halftone", "Comic Halftone", Swim::Replay::ShaderKind::Screen,
				"Comic-book halftone dots, posterized colour and ink outlines.",
				R"lab(#include "ShaderLab.slang"

// Comic book: halftone dots, posterized colour and ink outlines from depth edges.
struct Params
{
	[Param("dot_size", "Dot Size", 2, 24, 7)] float dotSize;
	[Param("levels", "Colour Levels", 2, 8, 4)] float levels;
	[Param("ink", "Ink Lines", 0, 1, 1)] float ink;
	[Param("angle", "Screen Angle", 0, 90, 45)] float angle;
	[Color("paper", "Paper", 1, 0.96, 0.88)] float3 paper;
	[Choice("pattern", "Pattern", "Dots|Lines|Cross", 0)] uint pattern;
};

float4 Screen(LabPixel p)
{
	const Params k = LabParam();
	const float a = radians(k.angle);
	const float2 rotated = mul(float2x2(cos(a), -sin(a), sin(a), cos(a)), float2(p.pixel));
	const float2 cell = frac(rotated / k.dotSize) - 0.5;
	const float luma = LabLuma(p.color);
	float shape = length(cell) * 1.414;

	if (k.pattern == 1u)
	{
		shape = abs(cell.y) * 2.0;
	}
	else if (k.pattern == 2u)
	{
		shape = min(abs(cell.x), abs(cell.y)) * 2.0;
	}

	const float coverage = smoothstep(shape - 0.08, shape + 0.08, sqrt(1.0 - saturate(luma)));
	const float3 poster = floor(LabLinearToSrgb(p.color) * k.levels + 0.5) / k.levels;
	float3 color = lerp(k.paper * LabSrgbToLinear(poster), LabSrgbToLinear(poster) * 0.25, coverage);

	// Ink where depth jumps.
	const float2 px = 1.0 / LabResolution();
	const float d = p.depth;
	const float edge = abs(LabDepthAt(p.uv + float2(px.x, 0)) - d) + abs(LabDepthAt(p.uv + float2(0, px.y)) - d);
	color *= 1.0 - k.ink * smoothstep(0.0005, 0.003, edge / max(d, 1e-4));
	return float4(color, 1.0);
}
)lab" },
			{ "glow", "Glow", Swim::Replay::ShaderKind::Screen, "A soft glow from the bright parts of the frame, optionally pulsing.",
				R"lab(#include "ShaderLab.slang"

// A soft glow from the bright parts of the frame (a 16-tap ring blur of the highlights).
struct Params
{
	[Param("strength", "Strength", 0, 4, 1.2)] float strength;
	[Param("radius", "Radius", 1, 80, 24)] float radius;
	[Param("threshold", "Threshold", 0, 1, 0.6)] float threshold;
	[Color("color", "Glow Colour", 1, 0.9, 0.8)] float3 color;
	[Param("pulse", "Pulse Speed", 0, 10, 0)] float pulse;
};

float4 Screen(LabPixel p)
{
	const Params k = LabParam();
	const float2 px = 1.0 / LabResolution();
	float3 glow = 0.0;

	for (int i = 0; i < 16; ++i)
	{
		const float a = float(i) * 2.399963;
		const float r = sqrt((float(i) + 0.5) / 16.0) * k.radius;
		const float3 c = LabColor(p.uv + float2(cos(a), sin(a)) * r * px);
		glow += max(c - k.threshold, 0.0);
	}

	const float beat = k.pulse > 0.0 ? 0.6 + 0.4 * sin(p.time * k.pulse * 6.2831853) : 1.0;
	return float4(p.color + glow / 16.0 * k.strength * k.color * beat, 1.0);
}
)lab" },
			{ "distortion", "Distortion", Swim::Replay::ShaderKind::Screen, "Heat-haze distortion from moving noise.",
				R"lab(#include "ShaderLab.slang"

// Heat-haze style distortion: the frame pushed around by moving noise.
struct Params
{
	[Param("amount", "Amount", 0, 0.05, 0.01)] float amount;
	[Param("scale", "Noise Scale", 0.5, 40, 8)] float scale;
	[Param("speed", "Speed", 0, 10, 1.5)] float speed;
	[Toggle("sky_only", "Sky Only", 0)] uint skyOnly;
};

float4 Screen(LabPixel p)
{
	const Params k = LabParam();

	if (k.skyOnly != 0u && !p.sky)
	{
		return float4(p.color, 0.0);
	}

	const float3 q = float3(p.uv * k.scale, p.time * k.speed);
	const float2 offset = float2(LabNoise(q), LabNoise(q + 19.7)) - 0.5;
	return float4(LabColor(p.uv + offset * k.amount * 2.0), 1.0);
}
)lab" },
			{ "raymarch", "Raymarch", Swim::Replay::ShaderKind::Screen,
				"A raymarched signed-distance shape in the world, hidden by the scene's depth.",
				R"lab(#include "ShaderLab.slang"

// A raymarched signed-distance shape in the world, hidden behind the scene by depth.
struct Params
{
	[Param("center", "Centre", -100, 100, 0)] float3 center;
	[Param("radius", "Radius", 0.1, 20, 2)] float radius;
	[Param("wobble", "Wobble", 0, 1, 0.3)] float wobble;
	[Color("color", "Colour", 0.2, 0.7, 1.0)] float3 color;
	[Param("steps", "Steps", 8, 128, 64)] float steps;
};

float Distance(float3 p, Params k, float time)
{
	const float3 q = p - k.center;
	return length(q) - k.radius * (1.0 + k.wobble * 0.2 * sin(q.x * 3.0 + time * 2.0) * sin(q.y * 3.0 + time * 1.7));
}

float4 Screen(LabPixel p)
{
	const Params k = LabParam();
	const float3 origin = LabFrame[0].Camera.xyz;
	const float3 ray = LabRay(p.uv);
	const float limit = p.sky ? 1e4 : length(LabWorld(p.uv) - origin);
	float t = 0.0;

	for (int i = 0; i < int(clamp(k.steps, 8.0, 128.0)); ++i)
	{
		const float d = Distance(origin + ray * t, k, p.time);

		if (d < 0.002 * t)
		{
			const float3 hit = origin + ray * t;
			const float e = 0.01;
			const float3 n = normalize(float3(Distance(hit + float3(e, 0, 0), k, p.time) - d,
				Distance(hit + float3(0, e, 0), k, p.time) - d, Distance(hit + float3(0, 0, e), k, p.time) - d));
			const float light = saturate(dot(n, normalize(LabFrame[0].Sun.xyz))) * 0.8 + 0.2;
			const float rim = pow(1.0 - saturate(dot(n, -ray)), 3.0);
			return float4(k.color * light + rim, 1.0);
		}

		t += d;

		if (t > limit)
		{
			break;
		}
	}

	return float4(p.color, 0.0);
}
)lab" },
			{ "smoke", "Smoke", Swim::Replay::ShaderKind::Volume, "Rolling smoke filling the placed box or sphere, lit by the sun.",
				R"lab(#include "ShaderLab.slang"

// Rolling smoke filling the placed box or sphere, lit by the sun.
struct Params
{
	[Param("density", "Density", 0, 8, 1.5)] float density;
	[Param("scale", "Noise Scale", 0.05, 4, 0.6)] float scale;
	[Param("speed", "Rise Speed", 0, 4, 0.6)] float speed;
	[Param("softness", "Edge Softness", 0, 1, 0.5)] float softness;
	[Color("color", "Colour", 0.8, 0.8, 0.82)] float3 color;
};

LabMedium Volume(LabPoint p)
{
	const Params k = LabParam();
	const float3 q = p.world * k.scale + float3(0.0, -p.time * k.speed, p.time * 0.2);
	const float edge = 1.0 - smoothstep(1.0 - k.softness, 1.0, max(max(abs(p.local.x), abs(p.local.y)), abs(p.local.z)));
	LabMedium m;
	m.density = k.density * saturate(LabFbm(q, 5) * 1.6 - 0.45) * edge;
	m.albedo = k.color;
	m.emission = 0.0;
	return m;
}
)lab" },
			{ "fog", "Ground Fog", Swim::Replay::ShaderKind::Volume, "Low fog, thick at the bottom of the shape and thinning upward.",
				R"lab(#include "ShaderLab.slang"

// Low ground fog: thick at the bottom of the shape, thinning upward.
struct Params
{
	[Param("density", "Density", 0, 4, 0.6)] float density;
	[Param("falloff", "Height Falloff", 0.5, 8, 2.5)] float falloff;
	[Param("drift", "Drift", 0, 2, 0.2)] float drift;
	[Color("color", "Colour", 0.75, 0.8, 0.9)] float3 color;
};

LabMedium Volume(LabPoint p)
{
	const Params k = LabParam();
	const float height = saturate(p.local.y * 0.5 + 0.5);
	const float n = LabFbm(p.world * 0.3 + float3(p.time * k.drift, 0.0, 0.0), 3);
	LabMedium m;
	m.density = k.density * exp(-height * k.falloff) * (0.6 + 0.8 * n);
	m.albedo = k.color;
	m.emission = 0.0;
	return m;
}
)lab" },
			{ "energy", "Energy Ball", Swim::Replay::ShaderKind::Volume, "A glowing ball of emissive swirls.",
				R"lab(#include "ShaderLab.slang"

// A glowing energy ball: emissive swirls, brightest at the core.
struct Params
{
	[Color("color", "Colour", 0.3, 0.7, 4.0)] float3 color;
	[Param("intensity", "Intensity", 0, 20, 4)] float intensity;
	[Param("swirl", "Swirl Speed", 0, 10, 2)] float swirl;
	[Param("detail", "Detail", 0.5, 8, 3)] float detail;
};

LabMedium Volume(LabPoint p)
{
	const Params k = LabParam();
	const float r = length(p.local);
	const float a = p.time * k.swirl;
	const float3 q = float3(p.local.x * cos(a) - p.local.z * sin(a), p.local.y, p.local.x * sin(a) + p.local.z * cos(a));
	const float n = LabFbm(q * k.detail + p.time * 0.5, 4);
	const float core = saturate(1.0 - r);
	LabMedium m;
	m.density = 0.5 * core;
	m.albedo = 0.0;
	m.emission = k.color * k.intensity * core * core * (0.4 + n);
	return m;
}
)lab" },
			{ "hologram", "Hologram", Swim::Replay::ShaderKind::Object,
				"Scanlines, a fresnel rim and flicker on the surfaces inside the shape.",
				R"lab(#include "ShaderLab.slang"

// A hologram look on the surfaces inside the placed shape: scanlines, fresnel rim, flicker.
struct Params
{
	[Color("color", "Colour", 0.2, 0.9, 1.4)] float3 color;
	[Param("lines", "Scanlines", 0, 200, 60)] float lines;
	[Param("rim", "Rim", 0, 8, 3)] float rim;
	[Param("flicker", "Flicker", 0, 1, 0.2)] float flicker;
	[Param("mix", "Mix", 0, 1, 0.85)] float mixAmount;
};

float4 Surface(LabSurface s)
{
	const Params k = LabParam();
	const float fresnel = pow(1.0 - saturate(dot(s.normal, s.view)), k.rim);
	const float scan = 0.6 + 0.4 * sin(s.world.y * k.lines - s.time * 8.0);
	const float flick = 1.0 - k.flicker * LabNoise(float2(s.time * 30.0, 0.0));
	const float3 color = k.color * (0.3 + fresnel * 2.0) * scan * flick + s.color * 0.2;
	return float4(color, k.mixAmount);
}
)lab" },
			{ "dissolve", "Dissolve", Swim::Replay::ShaderKind::Object, "Burns the surfaces inside the shape away with a glowing edge.",
				R"lab(#include "ShaderLab.slang"

// Burns the surfaces inside the shape away over the clip, with a glowing edge.
struct Params
{
	[Param("progress", "Progress", 0, 1, 0.5)] float progress;
	[Toggle("over_clip", "Follow The Clip", 1)] uint overClip;
	[Param("scale", "Noise Scale", 0.1, 10, 2)] float scale;
	[Color("edge", "Edge Colour", 4, 1.5, 0.3)] float3 edge;
	[Param("width", "Edge Width", 0.001, 0.3, 0.06)] float width;
};

float4 Surface(LabSurface s)
{
	const Params k = LabParam();
	const float amount = k.overClip != 0u ? s.progress : k.progress;
	const float n = LabFbm(s.world * k.scale, 4);
	const float cut = n - amount * 1.1 + 0.05;

	if (cut < 0.0)
	{
		return float4(0.0, 0.0, 0.0, 1.0);
	}

	const float glow = 1.0 - smoothstep(0.0, k.width, cut);
	return float4(s.color + k.edge * glow, 1.0);
}
)lab" },
		};
		return templates;
	}

} // namespace Engine::ShaderLabSources
