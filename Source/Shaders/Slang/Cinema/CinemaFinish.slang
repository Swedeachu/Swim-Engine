// Cinema's darkroom: the traced samples to a finished picture. One pass per CINEMA_PASS:
// resolve and firefly clamp, haze blur, non-local means denoise, bloom pyramid, and the grade.

struct FinishConstants
{
	uint Width;
	uint Height;
	uint Frame;
	uint Denoise;
	float Exposure;
	float Bloom;
	float Vignette;
	float Grain;
	float Fringe;
	float Fade; // 0: black.
	float2 Padding;
};

StructuredBuffer<FinishConstants> Finish;
[[vk::push_constant]] ConstantBuffer<uint4> Push;

float Luminance(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

uint At(int2 p, uint2 size)
{
	p = clamp(p, 0, int2(size) - 1);
	return uint(p.x) + uint(p.y) * size.x;
}

uint2 LevelSize(uint level)
{
	return max(uint2(Finish[0].Width, Finish[0].Height) >> level, 1u);
}

uint LevelStart(uint level) // Level 1 starts at 0.
{
	uint start = 0u;
	for (uint i = 1u; i < level; ++i)
	{
		const uint2 s = LevelSize(i);
		start += s.x * s.y;
	}
	return start;
}

#if CINEMA_PASS == 0 // Means, without the paint, and their variance.
StructuredBuffer<float4> ColorEven;
StructuredBuffer<float4> ColorOdd;
StructuredBuffer<float4> FeatureNormal;
StructuredBuffer<float4> FeatureAlbedo;
StructuredBuffer<float4> HazeSum;
RWStructuredBuffer<float4> Light;	 // rgb; w: variance of its luminance.
RWStructuredBuffer<float4> Guide;	 // Normal, distance.
RWStructuredBuffer<float4> Paint;
RWStructuredBuffer<float4> HazeA;

float3 Mean(uint i)
{
	const float4 c = ColorEven[i] + ColorOdd[i];
	return c.rgb / max(c.w, 1.0);
}

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const uint2 size = uint2(Finish[0].Width, Finish[0].Height);
	if (any(id.xy >= size))
	{
		return;
	}
	const uint i = At(int2(id.xy), size);
	const float count = max(FeatureAlbedo[i].w, 1.0);
	const float3 paint = FeatureAlbedo[i].rgb / count + 0.03;
	const float3 even = ColorEven[i].rgb / max(ColorEven[i].w, 1.0);
	const float3 odd = ColorOdd[i].rgb / max(ColorOdd[i].w, 1.0);
	float3 mean = Mean(i);
	// A pixel far above the second brightest around it is a stray path.
	float first = 0.0;
	float second = 0.0;
	for (int k = 0; k < 9; ++k)
	{
		if (k != 4)
		{
			const float l = Luminance(Mean(At(int2(id.xy) + int2(k % 3 - 1, k / 3 - 1), size)));
			second = max(second, min(first, l));
			first = max(first, l);
		}
	}
	const float l = Luminance(mean);
	mean *= Finish[0].Denoise != 0u ? min(1.0, (second * 1.25 + 0.002) / max(l, 1e-5)) : 1.0;
	const float difference = (Luminance(even / paint) - Luminance(odd / paint)) * 0.5;
	Light[i] = float4(mean / paint, difference * difference);
	Guide[i] = FeatureNormal[i] / count;
	Paint[i] = float4(paint, 1.0);
	HazeA[i] = float4(HazeSum[i].rgb / count, 0.0);
}

#elif CINEMA_PASS == 1 // Haze: wide a-trous blur, step Push.x, A to B or (Push.y) B to A.
StructuredBuffer<float4> Guide;
RWStructuredBuffer<float4> HazeA;
RWStructuredBuffer<float4> HazeB;

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const uint2 size = uint2(Finish[0].Width, Finish[0].Height);
	if (any(id.xy >= size))
	{
		return;
	}
	const uint i = At(int2(id.xy), size);
	static const float kernel[3] = { 0.375, 0.25, 0.0625 };
	float3 sum = 0.0;
	float total = 0.0;
	for (int y = -2; y <= 2; ++y)
	{
		for (int x = -2; x <= 2; ++x)
		{
			const uint j = At(int2(id.xy) + int2(x, y) * int(Push.x), size);
			const float w = kernel[abs(x)] * kernel[abs(y)] * exp(-abs(Guide[j].w - Guide[i].w) * 1.2);
			sum += w * (Push.y == 0u ? HazeA[j].rgb : HazeB[j].rgb);
			total += w;
		}
	}
	if (Push.y == 0u)
	{
		HazeB[i] = float4(sum / total, 0.0);
	}
	else
	{
		HazeA[i] = float4(sum / total, 0.0);
	}
}

#elif CINEMA_PASS == 2 // Smooth variance.
StructuredBuffer<float4> Light;
RWStructuredBuffer<float> Variance;

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const uint2 size = uint2(Finish[0].Width, Finish[0].Height);
	if (any(id.xy >= size))
	{
		return;
	}
	float sum = 0.0;
	for (int k = 0; k < 49; ++k)
	{
		sum += Light[At(int2(id.xy) + int2(k % 7 - 3, k / 7 - 3), size)].w;
	}
	Variance[At(int2(id.xy), size)] = sum / 49.0;
}

#elif CINEMA_PASS == 3 // Non-local means; rows Push.x to Push.y.
StructuredBuffer<float4> Light;
StructuredBuffer<float> Variance;
StructuredBuffer<float4> Guide;
StructuredBuffer<float4> Paint;
StructuredBuffer<float4> HazeA;
RWStructuredBuffer<float4> Picture;

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const uint2 size = uint2(Finish[0].Width, Finish[0].Height);
	const int2 p = int2(id.xy) + int2(0, Push.x);
	if (p.x >= int(size.x) || p.y >= int(min(size.y, Push.y)))
	{
		return;
	}
	const uint i = At(p, size);
	float3 result = Light[i].rgb;
	if (Finish[0].Denoise != 0u)
	{
		const float vi = Variance[i];
		const float4 gi = Guide[i];
		const float3 ai = Paint[i].rgb;
		float3 sum = 0.0;
		float total = 0.0;
		for (int y = -7; y <= 7; ++y)
		{
			for (int x = -7; x <= 7; ++x)
			{
				const int2 q = p + int2(x, y);
				if (any(q < 0) || any(q >= int2(size)))
				{
					continue;
				}
				const uint j = At(q, size);
				const float vj = Variance[j];
				float distance = 0.0;
				for (int k = 0; k < 9; ++k)
				{
					const int2 o = int2(k % 3 - 1, k / 3 - 1);
					const float d = Luminance(Light[At(p + o, size)].rgb) - Luminance(Light[At(q + o, size)].rgb);
					distance += (d * d - (vi + min(vi, vj))) / (1e-6 + 0.36 * (vi + vj));
				}
				const float4 gj = Guide[j];
				const float3 normal = gi.xyz - gj.xyz;
				const float3 paint = (ai - Paint[j].rgb) / (ai + 0.05);
				const float w = exp(-max(distance / 9.0, 0.0) - dot(normal, normal) * 22.0 - dot(paint, paint) * 3.0 - abs(gi.w - gj.w) * 6.0);
				sum += Light[j].rgb * w;
				total += w;
			}
		}
		result = sum / total;
	}
	Picture[i] = float4(result * Paint[i].rgb + HazeA[i].rgb, 1.0);
}

#elif CINEMA_PASS == 4 // Bloom down to level Push.x.
StructuredBuffer<float4> Picture;
RWStructuredBuffer<float4> Pyramid;

float3 Texel(int2 p, uint level)
{
	const uint2 size = LevelSize(level);
	return level == 0u ? min(Picture[At(p, size)].rgb, 60.0) : Pyramid[LevelStart(level) + At(p, size)].rgb;
}

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const uint2 size = LevelSize(Push.x);
	if (any(id.xy >= size))
	{
		return;
	}
	static const float kernel[4] = { 0.125, 0.375, 0.375, 0.125 };
	float3 sum = 0.0;
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			sum += Texel(int2(id.xy) * 2 + int2(x, y) - 1, Push.x - 1u) * (kernel[x] * kernel[y]);
		}
	}
	Pyramid[LevelStart(Push.x) + At(int2(id.xy), size)] = float4(sum, 0.0);
}

#elif CINEMA_PASS == 5 // Bloom up into level Push.x from the one below it.
RWStructuredBuffer<float4> Pyramid;

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const uint2 size = LevelSize(Push.x);
	if (any(id.xy >= size))
	{
		return;
	}
	const uint2 below = LevelSize(Push.x + 1u);
	const uint start = LevelStart(Push.x + 1u);
	const float2 at = (float2(id.xy) + 0.5) * 0.5 - 0.5;
	const int2 b = int2(floor(at));
	const float2 f = at - float2(b);
	float3 sum = 0.0;
	for (int y = -1; y <= 2; ++y)
	{
		for (int x = -1; x <= 2; ++x)
		{
			const float2 d = abs(float2(x, y) - f);
			const float2 w = max(1.0 - d * 0.5, 0.0) * 0.5;
			sum += Pyramid[start + At(b + int2(x, y), below)].rgb * (w.x * w.y);
		}
	}
	const uint i = LevelStart(Push.x) + At(int2(id.xy), size);
	Pyramid[i] = float4(Pyramid[i].rgb * 0.42 + sum * 0.72, 0.0);
}

#elif CINEMA_PASS == 6 // Lens, film and the screen's encoding.
StructuredBuffer<float4> Picture;
StructuredBuffer<float4> Pyramid;
RWStructuredBuffer<uint> Output;

float3 Sharp(float2 p, uint2 size)
{
	const float2 at = p - 0.5;
	const int2 b = int2(floor(at));
	const float2 f = at - float2(b);
	return lerp(lerp(Picture[At(b, size)].rgb, Picture[At(b + int2(1, 0), size)].rgb, f.x),
		lerp(Picture[At(b + int2(0, 1), size)].rgb, Picture[At(b + int2(1, 1), size)].rgb, f.x), f.y);
}

float3 Soft(float2 p)
{
	const uint2 size = LevelSize(1u);
	const float2 at = p * 0.5 - 0.5;
	const int2 b = int2(floor(at));
	const float2 f = at - float2(b);
	return lerp(lerp(Pyramid[At(b, size)].rgb, Pyramid[At(b + int2(1, 0), size)].rgb, f.x),
		lerp(Pyramid[At(b + int2(0, 1), size)].rgb, Pyramid[At(b + int2(1, 1), size)].rgb, f.x), f.y);
}

float3 Film(float3 c)
{
	// The ACES reference and output transforms, as fitted by Stephen Hill.
	c = float3(dot(c, float3(0.59719, 0.35458, 0.04823)), dot(c, float3(0.07600, 0.90834, 0.01566)), dot(c, float3(0.02840, 0.13383, 0.83777)));
	c = (c * (c + 0.0245786) - 0.000090537) / (c * (0.983729 * c + 0.4329510) + 0.238081);
	c = float3(dot(c, float3(1.60475, -0.53108, -0.07367)), dot(c, float3(-0.10208, 1.10813, -0.00605)), dot(c, float3(-0.00327, -0.07276, 1.07602)));
	return saturate(c);
}

uint Hash(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	return x ^ (x >> 16);
}

[numthreads(8, 8, 1)] void computeMain(uint3 id: SV_DispatchThreadID)
{
	const FinishConstants f = Finish[0];
	const uint2 size = uint2(f.Width, f.Height);
	if (any(id.xy >= size))
	{
		return;
	}
	const float2 p = float2(id.xy) + 0.5;
	const float2 middle = float2(size) * 0.5;
	const float2 away = (p - middle) / middle.y;
	const float2 shift = away * dot(away, away) * f.Fringe * float(size.y) / 1080.0;
	float3 c = float3(Sharp(p + shift, size).r, Sharp(p, size).g, Sharp(p - shift, size).b);
	c = lerp(c, Soft(p), f.Bloom);
	c *= f.Exposure * f.Fade;
	c *= 1.0 / pow(1.0 + dot(away, away) * f.Vignette, 2.0);
	c = Film(c);
	c = select(c <= 0.0031308, c * 12.92, 1.055 * pow(max(c, 1e-6), 1.0 / 2.4) - 0.055);
	const uint h = Hash(id.x + id.y * size.x + f.Frame * 7919u * 4099u);
	const float grain = float(h & 0xffffu) / 65535.0 + float(h >> 16) / 65535.0 - 1.0;
	const float middleTone = 1.0 - abs(Luminance(c) * 2.0 - 1.0);
	c += grain * (f.Grain * (0.35 + middleTone) * f.Fade + 0.5 / 255.0);
	const uint3 q = uint3(saturate(c) * 255.0 + 0.5);
	Output[id.x + id.y * size.x] = q.r | (q.g << 8) | (q.b << 16) | 0xff000000u;
}
#endif
