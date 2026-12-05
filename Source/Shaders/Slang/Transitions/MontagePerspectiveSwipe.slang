// Perspective Swipe (montage): a smooth swipe where the camera also turns slightly towards
// the move, so the picture swings in perspective as it slides. Params: 0 intensity
// (distance, frames), 1 motion blur, 2 direction (0-7), 3 turn (degrees).
#include "Transitions/TransitionCommon.slang"

struct PerspectiveSwipeCamera : IEditCamera
{
	float2 Travel;
	float2 Turn; // Yaw and pitch at the cut, radians.

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = EditSwipeCurve(t, 4.0) - (t >= 0.5 ? 1.0 : 0.0);
		shot.Offset = -Travel * s;
		shot.Tilt = Turn * s * 2.0;
		shot.Scale = 1.0 + 0.08 * abs(s) * 2.0 * length(Turn) * 4.0;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float2 dir = EditDirection8(Param(2));
	const float turn = max(Param(3), 0.0) * (TransitionPi / 180.0);
	PerspectiveSwipeCamera camera;
	camera.Travel = dir * EditFrameAlong(dir) * max(Param(0), 0.0);
	camera.Turn = float2(-dir.x, dir.y) * turn;
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
