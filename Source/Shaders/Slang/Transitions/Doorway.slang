// Doorway: From splits into two doors hinged at the sides that swing open towards the
// camera in perspective, darkening as they turn, while To comes forward out of the doorway
// and brightens. Params: 0 opening (degrees the doors swing), 1 field of view (degrees),
// 2 depth (how far back To starts), 3 shading.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float open = clamp(Param(0), 10.0, 170.0) * (TransitionPi / 180.0);
	const float fov = clamp(Param(1), 5.0, 120.0) * (TransitionPi / 180.0);
	const float focal = 0.5 / tan(fov * 0.5);
	const float shading = saturate(Param(3));
	const float2 s = TransitionSquare(uv);
	const float halfW = TransitionAspect() * 0.5;
	const float e = TransitionEaseInOut(p);
	const float swing = pow(e, 1.3) * open;
	// To: from further back (smaller and darker) to in place.
	const float scale = lerp(1.0 - max(Param(2), 0.0) * 0.25, 1.0, e);
	float3 color = SampleTo(TransitionMirror(0.5 + (uv - 0.5) / scale)) * lerp(0.35, 1.0, e);

	[unroll]
	for (int side = 0; side < 2; ++side)
	{
		const float sgn = side == 0 ? -1.0 : 1.0; // Left door hinged at -halfW, right at +halfW.
		// The door runs from its hinge towards the centre and swings towards the eye (-z). The
		// two doors stay on their own sides, so they never hide each other.
		const float3 hinge = float3(sgn * halfW, 0.0, focal);
		const float3 u = float3(-sgn * cos(swing), 0.0, -sin(swing));
		const float4 hit = TransitionPlaneHit(s, focal, hinge, u, float3(0.0, 1.0, 0.0));

		if (hit.z <= 0.0)
		{
			continue;
		}

		// The door spans 0..halfW from the hinge (a couple of pixels more, so the closed doors
		// meet without a seam): centre it for the coverage test.
		const float halfDoor = halfW * 0.5 + TransitionPixel() * 2.0 * hit.z;
		const float4 local = float4(hit.x - halfDoor, hit.y, hit.z, hit.w);
		const float cover = TransitionCardCoverage(local, float2(halfDoor, 0.5));

		if (cover <= 0.0)
		{
			continue;
		}

		const float2 q = TransitionFromSquare(float2(sgn * max(halfW - hit.x, 0.0), hit.y));
		const float shade = lerp(1.0, 0.25 + 0.75 * cos(swing * 0.9), shading);
		color = lerp(color, SampleFrom(q) * shade, cover);
	}

	return color;
}
