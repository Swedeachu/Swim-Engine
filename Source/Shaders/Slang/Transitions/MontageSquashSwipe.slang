// Squash Swipe (montage): a swipe that stretches the picture along its path as it speeds
// up, and squashes it briefly as To lands before it springs back to shape. Params:
// 0 intensity (distance, frames), 1 motion blur, 2 direction (0-7), 3 squash and stretch.
#include "Transitions/TransitionCommon.slang"

struct SquashSwipeCamera : IEditCamera
{
	float2 Travel;
	float2 Dir;
	float Amount;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = EditSwipeCurve(t, 4.0) - (t >= 0.5 ? 1.0 : 0.0);
		shot.Offset = -Travel * s;
		// Stretch with speed, then a squash on landing that springs back.
		const float speed = pow(1.0 - abs(2.0 * t - 1.0), 3.0);
		const float y = saturate((t - 0.5) * 2.0);
		const float land = t < 0.5 ? 0.0 : sin(saturate((y - 0.15) / 0.6) * TransitionPi) * exp(-y * 2.0);
		shot.Stretch = float3(Dir, Amount * (speed * 1.2 - land * 0.35));
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float2 dir = EditDirection8(Param(2));
	SquashSwipeCamera camera;
	camera.Travel = dir * EditFrameAlong(dir) * max(Param(0), 0.0);
	camera.Dir = dir;
	camera.Amount = max(Param(3), 0.0);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
