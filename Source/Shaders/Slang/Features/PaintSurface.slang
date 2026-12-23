// Car paint (MaterialDesc::CarPaint): the colour turns toward another one where the panel curves
// away from the eye, and metal flakes under the lacquer catch the light one by one as it moves.
// The red channel of the metal-rough texture says where the paint is (0 painted, 0.5 flakes
// alone, 1 not paint), so glass, tyres and chrome of the same material stay as they are.
#ifndef SWIM_PAINT_SURFACE_SLANG
#define SWIM_PAINT_SURFACE_SLANG

static const float PaintFlakesPerUv = 8000.0; // About 2.5 mm each on a body with 1.2 m to a palette swatch.

float3 PaintHash(float2 p)
{
	float3 q = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
	q += dot(q, q.yxz + 33.33);
	return frac((q.xxy + q.yzz) * q.zyx);
}

// effect: the colour at the edges (linear) and how much flake; footprint: texture coordinates per pixel.
float3 PaintOnSurface(float3 baseColor, float mask, float4 effect, float3 normal, float3 view, float2 uv, float footprint)
{
	const float coat = saturate(1.0 - mask);
	const float facing = saturate(dot(normal, view));
	const float away = 1.0 - facing;
	float3 color = lerp(baseColor, effect.rgb, saturate(coat * 2.0 - 1.0) * saturate(away * away * 1.7));
	const float flake = effect.a * coat;

	if (flake > 0.0)
	{
		// Too small to see from afar: there only their sheen is left.
		const float near = saturate(1.6 - footprint * PaintFlakesPerUv * 0.6);
		const float3 h = PaintHash(floor(uv * PaintFlakesPerUv));
		const float3 tilted = normalize(normal + (h - 0.5) * 0.85);
		const float spark = pow(saturate(dot(tilted, view)), 48.0) * (0.35 + h.x);
		const float sheen = facing * facing * facing;
		color *= 1.0 + flake * (0.45 * sheen + near * (1.3 * spark - 0.12));
	}

	return color;
}

#endif
