// Page Turn: From curls up from one edge like a page being turned, rolling over a cylinder
// (shaded along the curl, its underside showing a faint, mirrored print of the picture) and
// casting a soft shadow on To beneath. Params: 0 angle (degrees, the direction the curl
// travels; 0: from the right edge to the left), 1 curl radius (fraction of the height),
// 2 underside print (how much of the picture shows through the back), 3 shadow.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float angle = Param(0) * (TransitionPi / 180.0);
	const float radius = max(Param(1), 0.01);
	const float print = saturate(Param(2));
	const float2 halfSize = float2(TransitionAspect(), 1.0) * 0.5;
	// Curl axes: x runs against the travel (the page lifts from +x), y along the curl line.
	const float2 ax = float2(-cos(angle), -sin(angle));
	const float2 ay = float2(-ax.y, ax.x);
	const float2 s = TransitionSquare(uv);
	const float x = dot(s, ax);
	const float y = dot(s, ay);
	const float extent = abs(ax.x) * halfSize.x + abs(ax.y) * halfSize.y;
	// The curl line runs from beyond the lifting edge to past the far edge by its radius.
	const float c = lerp(extent + 0.01, -extent - radius * 1.2 - 0.02, TransitionEaseInOut(p));
	const float3 to = SampleTo(uv);
	float3 color = 0.0;
	float alpha = 0.0; // Coverage accumulated front to back (topmost layer first).

	// Candidate page points over this pixel, topmost first: the turned-over flat part, the
	// cylinder's upper (underside) half, its lower (front) half, then the page still flat.
	[unroll]
	for (int layer = 0; layer < 4; ++layer)
	{
		float arc = 0.0;
		bool valid = false;
		bool underside = false;
		float shade = 1.0;

		if (layer == 0 && x < c)
		{
			arc = TransitionPi * radius + (c - x);
			valid = true;
			underside = true;
			shade = 0.92;
		}
		else if (layer == 1 && x >= c - radius && x <= c + radius)
		{
			// Upper half of the cylinder (seen from above: x = c + r sin a, a in [pi/2, pi]).
			const float a = TransitionPi - asin(clamp((x - c) / radius, -1.0, 1.0));
			valid = x >= c;
			arc = radius * a;
			underside = true;
			shade = 0.75 + 0.25 * sin(a);
		}
		else if (layer == 2 && x >= c && x <= c + radius)
		{
			const float a = asin(saturate((x - c) / radius));
			arc = radius * a;
			valid = true;
			shade = lerp(1.0, 0.55, pow(sin(a), 2.0)); // Darker as the surface turns away.
		}
		else if (layer == 3 && x < c)
		{
			arc = x - c; // Not curled: the page where it is.
			valid = true;
		}

		if (!valid)
		{
			continue;
		}

		// Back to the page's own coordinates and the picture rectangle.
		const float px = c + arc;
		const float2 page = ax * px + ay * y;
		const float2 outside = abs(page) - halfSize;
		const float cover = TransitionCoverage(max(outside.x, outside.y), 0.0) * (1.0 - alpha);

		if (cover <= 0.0)
		{
			continue;
		}

		float3 c3 = SampleFrom(TransitionFromSquare(page));

		if (underside)
		{
			// Paper seen from behind: light, with a faint mirrored print of the picture.
			c3 = lerp(float3(0.82, 0.82, 0.8), c3, print) * shade;
		}
		else
		{
			c3 *= shade;
		}

		color += c3 * cover;
		alpha += cover;
	}

	// Shadow on To ahead of the curl, falling off with distance from it.
	const float ahead = x - c;
	const float shadow = saturate(Param(3)) * 0.6 * exp(-max(ahead - radius * 0.3, 0.0) / (radius * 1.5)) * step(c - radius, x) *
		smoothstep(0.0, 0.05, p) * smoothstep(1.0, 0.9, p);
	return color + to * (1.0 - shadow) * (1.0 - alpha);
}
