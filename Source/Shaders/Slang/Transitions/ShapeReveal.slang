// Shape Reveal: To opens out from the centre inside a growing, turning shape (a polygon or a
// star) outlined by a thin border. Params: 0 sides (3-12), 1 star, 2 turn (degrees over the
// transition), 3 softness (fraction of the height), 4 border width (fraction of the height),
// 5-7 border colour (linear).
#include "Transitions/TransitionCommon.slang"

// Signed distance to a regular polygon (inner = cos(pi / sides)) or star (inner < that),
// circumradius 1: the point folded into one half-sector, against its one edge.
float ShapeDistance(float2 q, float sides, float inner)
{
	const float half = TransitionPi / sides;
	float a = atan2(q.y, q.x);
	a = a - 2.0 * half * floor(a / (2.0 * half) + 0.5);
	a = abs(a);
	const float r = length(q);
	const float2 pt = float2(cos(a), sin(a)) * r;
	const float2 A = float2(1.0, 0.0);
	const float2 B = float2(cos(half), sin(half)) * inner;
	const float2 e = B - A;
	const float h = saturate(dot(pt - A, e) / dot(e, e));
	const float dist = length(pt - A - e * h);
	const float side = e.x * (pt.y - A.y) - e.y * (pt.x - A.x);
	return side > 0.0 ? -dist : dist;
}

float3 Transition(float2 uv, float p)
{
	const float sides = clamp(round(Param(0)), 3.0, 12.0);
	const bool star = Param(1) > 0.5;
	const float inner = star ? 0.5 * cos(TransitionPi / sides) : cos(TransitionPi / sides);
	const float soft = max(Param(3), 0.0);
	const float border = max(Param(4), 0.0);
	const float e = TransitionEaseInOut(p);
	const float turn = Param(2) * (TransitionPi / 180.0) * (e - 1.0);
	// Distance from the centre to the shape's nearest edge, at circumradius 1.
	const float2 A = float2(1.0, 0.0);
	const float2 B = float2(cos(TransitionPi / sides), sin(TransitionPi / sides)) * inner;
	const float inradius = abs((B - A).y * A.x - (B - A).x * A.y) / length(B - A);
	const float reach = (length(float2(TransitionAspect(), 1.0)) * 0.5 + soft + border * 2.0 + 0.01) / inradius;
	const float size = max(e * reach, 1e-4);
	const float2 q = TransitionSquare(TransitionRotate(uv, 0.5, turn)) / size;
	const float d = ShapeDistance(q, sides, inner) * size;
	const float a = TransitionCoverage(d, soft);
	float3 color = lerp(SampleFrom(uv), SampleTo(uv), a);

	if (border > 0.0)
	{
		// The border sits just outside the shape (on From) and fades as the shape fills the frame.
		const float band = TransitionCoverage(d - border, soft * 0.5) * (1.0 - a);
		color = lerp(color, ParamColor(5), band * smoothstep(1.0, 0.85, e) * smoothstep(0.0, 0.05, e));
	}

	return color;
}
