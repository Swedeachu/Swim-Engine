// Cloud Dissolve: To drifts in through soft, smoky clouds of noise that grow until they cover
// the frame, with a faint glow along their edges. Params: 0 scale (clouds across the height),
// 1 softness, 2 drift (how far the clouds move), 3 edge glow.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float scale = max(Param(0), 0.1);
	const float soft = clamp(Param(1), 0.02, 1.0);
	const float2 drift = float2(0.6, -0.25) * Param(2) * p;
	const float n = TransitionFbm((TransitionSquare(uv) + drift) * scale + 31.7, 5);
	const float m = saturate((n - 0.22) / 0.56); // Spread the noise over 0..1.
	const float a = smoothstep(0.0, 1.0, saturate((p * (1.0 + soft) - m) / soft));
	const float3 color = lerp(SampleFrom(uv), SampleTo(uv), a);
	const float edge = a * (1.0 - a) * 4.0;
	return TransitionRollOff(color + edge * max(Param(3), 0.0) * 0.4 * (0.25 + color), 0.85);
}
