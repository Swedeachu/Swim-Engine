// Film Burn: the film overheats: hot spots bloom from the edge of the frame, eat through the
// picture with glowing white, orange and red rims, and To shows through the burned film.
// Params: 0-2 burn colour (linear), 3 intensity, 4 scale (blotches across the height),
// 5 softness.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float3 tint = ParamColor(0);
	const float intensity = max(Param(3), 0.0);
	const float scale = max(Param(4), 0.2);
	const float soft = clamp(Param(5), 0.02, 0.5);
	const float2 s = TransitionSquare(uv);

	// The burn order: noise plus a pull towards one side, so it starts at the frame's edge.
	const float n = TransitionFbm(s * scale + float2(3.1, 9.7) + float2(0.0, p * 0.3), 5);
	const float edge = saturate(0.5 - s.x / TransitionAspect() * 0.9 + s.y * 0.3);
	const float m = saturate(n * 0.65 + (1.0 - edge) * 0.55 - 0.1);
	const float front = p * (1.0 + 6.0 * soft) - 2.0 * soft;
	const float phi = front - m; // Positive: burned through.
	// To shows once the hot front has passed.
	const float a = smoothstep(0.0, 1.0, saturate(phi / (soft * 2.0)));
	float3 color = lerp(SampleFrom(uv), SampleTo(uv), a);

	// White-hot just inside the front, an orange-red scorch spreading ahead of it.
	const float hot = exp(-max(phi, 0.0) / (soft * 0.7)) * smoothstep(-soft * 0.6, 0.0, phi);
	const float scorch = exp(min(phi, 0.0) / (soft * 1.5)) * (1.0 - smoothstep(0.0, soft * 0.5, phi));
	const float3 heat = lerp(tint * float3(0.7, 0.2, 0.08), tint, scorch);
	const float env = smoothstep(0.0, 0.15, p) * smoothstep(1.0, 0.8, p);
	// The whole frame warms a little around the middle of the burn.
	const float wash = exp(-pow((p - 0.5) / 0.25, 2.0)) * 0.3;
	color = color * (1.0 + wash * intensity * 0.5) + tint * wash * intensity * 0.15 * (0.5 + n);
	color = color * (1.0 - scorch * 0.35) + heat * scorch * intensity * env * 0.9;
	color += lerp(tint, float3(1.0, 0.9, 0.7), 0.7) * hot * intensity * env * 2.5;
	return TransitionRollOff(color, 0.7);
}
