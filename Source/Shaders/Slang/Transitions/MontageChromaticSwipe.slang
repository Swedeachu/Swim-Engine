// Chromatic Swipe (montage): a smooth swipe whose colour channels travel a moment apart, so
// red leads and blue trails in streaked fringes that close up as To settles. Params:
// 0 intensity (distance, frames), 1 motion blur, 2 direction (0-7), 3 channel delay.
#include "Transitions/TransitionCommon.slang"

struct ChromaticSwipeCamera : IEditCamera
{
	float2 Travel;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = EditSwipeCurve(t, 4.0) - (t >= 0.5 ? 1.0 : 0.0);
		shot.Offset = -Travel * s;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float2 dir = EditDirection8(Param(2));
	ChromaticSwipeCamera camera;
	camera.Travel = dir * EditFrameAlong(dir) * max(Param(0), 0.0);
	// The delay fades at the ends so the transition starts and ends with clean colour.
	const float delay = max(Param(3), 0.0) * 0.035 * smoothstep(0.0, 0.2, p) * smoothstep(1.0, 0.8, p);
	return EditRenderDelayed(camera, uv, p, max(Param(1), 0.0) * 0.05, delay);
}
