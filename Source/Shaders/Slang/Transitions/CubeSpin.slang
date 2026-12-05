// Cube Spin: From and To are two sides of a cube that turns in perspective, backing away as
// its edge swings past, each face shaded by its angle, with motion blur on the turn.
// Params: 0 direction (0 left, 1 right, 2 up, 3 down), 1 field of view (degrees), 2 depth,
// 3 shading, 4 blur, 5-7 background colour (linear).
#include "Transitions/TransitionCommon.slang"

static const int CubeTaps = 8;

float3 CubeRotate(float3 v, float phi)
{
	const float c = cos(phi);
	const float s = sin(phi);
	return float3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

// One look at the cube turned by phi: colour premultiplied by coverage, coverage in w.
float4 CubeSample(float2 s, float2 halfSize, float focal, float phi, float depth, float shading, bool swapped, bool mirrored)
{
	const float w = halfSize.x * 2.0;
	const float3 centre = float3(0.0, 0.0, focal + w * 0.5 + depth * sin(phi * 2.0) * w);
	const float3 v = float3(0.0, 1.0, 0.0);
	float4 result = 0.0;

	[unroll]
	for (int face = 0; face < 2; ++face)
	{
		const float3 origin = centre + CubeRotate(face == 0 ? float3(0.0, 0.0, -w * 0.5) : float3(w * 0.5, 0.0, 0.0), phi);
		const float3 u = CubeRotate(face == 0 ? float3(1.0, 0.0, 0.0) : float3(0.0, 0.0, 1.0), phi);
		const float3 outward = CubeRotate(face == 0 ? float3(0.0, 0.0, -1.0) : float3(1.0, 0.0, 0.0), phi);

		if (dot(float3(s, focal), outward) >= 0.0)
		{
			continue; // Facing away.
		}

		const float4 hit = TransitionPlaneHit(s, focal, origin, u, v);
		const float cover = TransitionCardCoverage(hit, halfSize);

		if (cover <= 0.0)
		{
			continue;
		}

		float2 card = hit.xy;
		card.x = mirrored ? -card.x : card.x;
		card = swapped ? card.yx : card;
		const float2 q = TransitionFromSquare(card);
		const float3 c = face == 0 ? SampleFrom(q) : SampleTo(q);
		const float shade = lerp(1.0, 0.3 + 0.7 * pow(hit.w, 0.8), shading);
		result += float4(c * shade, 1.0) * cover;
	}

	return result;
}

float3 Transition(float2 uv, float p)
{
	const int direction = int(round(clamp(Param(0), 0.0, 3.0)));
	const bool swapped = direction >= 2;
	const bool mirrored = direction == 1 || direction == 3;
	const float fov = clamp(Param(1), 5.0, 120.0) * (TransitionPi / 180.0);
	const float focal = 0.5 / tan(fov * 0.5);
	float2 s = TransitionSquare(uv);
	float2 halfSize = float2(TransitionAspect(), 1.0) * 0.5;

	if (swapped)
	{
		s = s.yx;
		halfSize = halfSize.yx;
	}

	s.x = mirrored ? -s.x : s.x;
	const float depth = max(Param(2), 0.0);
	const float shading = saturate(Param(3));
	const float e = TransitionEaseInOut(p);
	const float speed = (TransitionEaseInOut(p + 0.01) - TransitionEaseInOut(p - 0.01)) / 0.02;
	const float streak = speed * 0.03 * max(Param(4), 0.0);
	const int taps = streak * halfSize.x * TransitionSize().y < 0.75 ? 1 : CubeTaps;
	const float jitter = TransitionJitter(uv);
	float4 sum = 0.0;

	for (int i = 0; i < taps; ++i)
	{
		const float k = taps == 1 ? 0.0 : (float(i) + jitter) / float(taps) - 0.5;
		sum += CubeSample(s, halfSize, focal, saturate(e + k * streak) * 0.5 * TransitionPi, depth, shading, swapped, mirrored);
	}

	sum /= float(taps);
	return sum.rgb + ParamColor(5) * saturate(1.0 - sum.w);
}
