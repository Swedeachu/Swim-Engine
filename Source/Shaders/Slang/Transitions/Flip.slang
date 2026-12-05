// Flip: the picture is a card that flips over in perspective, From on its front and To on
// its back, backing away a little as it turns and shaded as it goes edge-on. Params:
// 0 horizontal axis (flips top over bottom), 1 field of view (degrees), 2 depth (how far it
// backs away), 3 shading, 4-6 background colour (linear).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const bool horizontal = Param(0) > 0.5;
	const float fov = clamp(Param(1), 5.0, 120.0) * (TransitionPi / 180.0);
	const float focal = 0.5 / tan(fov * 0.5);
	float2 s = TransitionSquare(uv);
	float2 halfSize = float2(TransitionAspect(), 1.0) * 0.5;

	if (horizontal)
	{
		s = s.yx;
		halfSize = halfSize.yx;
	}

	const float e = TransitionEaseInOut(p);
	const float theta = e * TransitionPi;
	const float push = max(Param(2), 0.0) * sin(e * TransitionPi) * halfSize.x * 2.0;
	const float3 u = float3(cos(theta), 0.0, sin(theta));
	const float4 hit = TransitionPlaneHit(s, focal, float3(0.0, 0.0, focal + push), u, float3(0.0, 1.0, 0.0));
	const float cover = TransitionCardCoverage(hit, halfSize);
	const float3 background = ParamColor(4);

	if (cover <= 0.0)
	{
		return background;
	}

	// The front (normal away from the eye at rest) faces us for the first half turn.
	const bool back = cos(theta) * focal - sin(theta) * s.x < 0.0;
	float2 card = back ? float2(-hit.x, hit.y) : hit.xy;

	if (horizontal)
	{
		card = card.yx;
	}

	const float2 q = TransitionFromSquare(card);
	const float3 color = back ? SampleTo(q) : SampleFrom(q);
	const float shade = lerp(1.0, 0.35 + 0.65 * pow(hit.w, 0.7), saturate(Param(3)));
	return lerp(background, color * shade, cover);
}
