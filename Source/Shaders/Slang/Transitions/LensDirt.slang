// Lens Dirt Flash: a bright light swings across the lens and lights up the dust, smudges and
// specks on its glass; the shots change under the glare. Params: 0-2 colour (linear),
// 3 intensity, 4 dirt (how much of the glass is dirty), 5 light path (-1: right to left,
// 1: left to right).
#include "Transitions/TransitionCommon.slang"

// Specks: one soft disc per cell (a few cell sizes), plus smudges from fractal noise.
float LensDirtMask(float2 s, float amount)
{
	float dirt = 0.0;

	[unroll]
	for (int layer = 0; layer < 2; ++layer)
	{
		const float scale = layer == 0 ? 9.0 : 22.0;
		const float2 g = s * scale + float(layer) * 7.13;
		const float2 cell = floor(g);

		[unroll]
		for (int y = -1; y <= 1; ++y)
		{
			[unroll]
			for (int x = -1; x <= 1; ++x)
			{
				const float2 c = cell + float2(x, y);
				const uint hx = uint(int(c.x) + 4096);
				const uint hy = uint(int(c.y) + 4096) + uint(layer) * 977u;
				const float present = TransitionHash(hx, hy);

				if (present > amount * 0.7)
				{
					continue;
				}

				const float2 centre = c + float2(TransitionHash(hx * 3u, hy), TransitionHash(hx, hy * 5u));
				const float radius = lerp(0.12, 0.45, TransitionHash(hx * 7u, hy * 11u)) * (layer == 0 ? 1.0 : 0.6);
				const float d = length(g - centre) / radius;
				const float disc = smoothstep(1.0, 0.6, d) * (0.6 + 0.4 * smoothstep(0.5, 1.0, d)); // Brighter rims.
				dirt += disc * lerp(0.3, 1.0, TransitionHash(hy, hx));
			}
		}
	}

	const float smudge = smoothstep(0.45, 0.85, TransitionFbm(s * 2.5 + 5.0, 4)) * amount;
	return dirt + smudge * 0.8;
}

float3 Transition(float2 uv, float p)
{
	const float3 tint = ParamColor(0);
	const float intensity = max(Param(3), 0.0);
	const float amount = saturate(Param(4));
	const float path = clamp(Param(5), -1.0, 1.0);
	const float env = exp(-pow((p - 0.5) / 0.2, 2.0));
	const float mixTo = smoothstep(0.42, 0.58, p);
	float3 color = lerp(SampleFrom(uv), SampleTo(uv), mixTo);
	const float2 s = TransitionSquare(uv);

	// The light: a broad hot spot moving across along a gentle arc.
	const float x = (p - 0.5) * 1.6 * path * TransitionAspect() * 0.5;
	const float2 light = float2(x, -0.15 + 0.1 * x * x);
	const float d = length(s - light);
	const float spot = exp(-d * d * 3.0);
	const float hot = exp(-d * d * 40.0);
	const float dirt = LensDirtMask(s, amount);

	const float3 glare = tint * (spot * 0.6 + hot * 1.5 + dirt * spot * 1.8) * intensity * env;
	color = color * (1.0 + spot * intensity * env) + glare;
	return TransitionRollOff(color, 0.7);
}
