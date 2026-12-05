// Smooth Swipe (montage): the camera whips sideways: From accelerates out with a heavy
// directional streak, the cut lands at the fastest point, and To glides in and settles.
// Params: 0 intensity (distance, frames), 1 motion blur, 2 direction (0-7: right, then
// clockwise in 45 degree steps), 3 sharpness.
#include "Transitions/TransitionCommon.slang"

struct SwipeCamera : IEditCamera
{
	float2 Travel; // The picture's travel over the whole swipe, square units.
	float Power;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = EditSwipeCurve(t, Power) - (t >= 0.5 ? 1.0 : 0.0);
		shot.Offset = -Travel * s;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float2 dir = EditDirection8(Param(2));
	SwipeCamera camera;
	camera.Travel = dir * EditFrameAlong(dir) * max(Param(0), 0.0);
	camera.Power = clamp(Param(3), 1.5, 8.0);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
