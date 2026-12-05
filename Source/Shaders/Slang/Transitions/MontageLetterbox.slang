// Letterbox Snap (montage): cinematic bars slam in on the beat with a jolt of the camera,
// hold over To, and slide away; or, closed, they shut together on the cut like a shutter
// and spring open. Params: 0 intensity (impact), 1 motion blur, 2 bar aspect (width /
// height inside the bars), 3 close (the bars meet on the cut), 4-6 bar colour (linear).
#include "Transitions/TransitionCommon.slang"

struct LetterboxCamera : IEditCamera
{
	float Impact;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float y = saturate((t - 0.5) * 2.0);
		const float jolt = t < 0.5 ? 0.0 : exp(-y * 8.0) * cos(y * 34.0);
		shot.Offset = float2(0.0, -Impact * 0.02 * jolt);
		shot.Scale = 1.0 + Impact * 0.03 * abs(jolt);
		return shot;
	}
};

// Each bar's height (fraction of the frame) at time t.
float LetterboxBar(float t, float bar, bool close)
{
	if (close)
	{
		// Shut by the cut, open again with a spring.
		return t < 0.5 ? 0.5 * TransitionEaseInCubic(saturate((t - 0.2) / 0.3))
					   : 0.5 * max(1.0 - TransitionEaseOutBack(saturate((t - 0.5) / 0.3), 0.8), 0.0);
	}

	// Slam in on the beat with an overshoot, hold, slide out at the end.
	if (t < 0.8)
	{
		return bar * TransitionEaseOutBack(saturate((t - 0.38) / 0.12), 1.4) * step(0.38, t);
	}

	return bar * (1.0 - TransitionEaseInCubic(saturate((t - 0.8) / 0.2)));
}

float3 Transition(float2 uv, float p)
{
	const float shutter = max(Param(1), 0.0) * 0.05;
	LetterboxCamera camera;
	camera.Impact = max(Param(0), 0.0);
	const float3 picture = EditRender(camera, uv, p, shutter);
	const float aspect = max(Param(2), 1.0);
	const float bar = max(0.5 * (1.0 - TransitionAspect() / aspect), 0.0);
	const bool close = Param(3) > 0.5;
	// Bar coverage averaged over the shutter (the bars streak as they slam).
	const float edge = min(uv.y, 1.0 - uv.y);
	float cover = 0.0;

	[unroll]
	for (int i = 0; i < 8; ++i)
	{
		const float t = p + ((float(i) + 0.5) / 8.0 - 0.5) * shutter;
		cover += TransitionCoverage(edge - LetterboxBar(t, bar, close), 0.0);
	}

	cover /= 8.0;
	return lerp(picture, ParamColor(4), cover);
}
