// Roll Swipe (montage): a smooth swipe with a camera roll, From tipping over as it leaves
// and To rolling level as it settles. Params: 0 intensity (distance, frames), 1 motion
// blur, 2 direction (0-7), 3 roll (degrees at the cut).
#include "Transitions/TransitionCommon.slang"

struct RollSwipeCamera : IEditCamera
{
	float2 Travel;
	float Roll;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = EditSwipeCurve(t, 4.0) - (t >= 0.5 ? 1.0 : 0.0);
		shot.Offset = -Travel * s;
		shot.Angle = Roll * s * 2.0;
		shot.Scale = 1.0 + abs(sin(shot.Angle)) * 0.6; // Keeps the corners filled.
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float2 dir = EditDirection8(Param(2));
	RollSwipeCamera camera;
	camera.Travel = dir * EditFrameAlong(dir) * max(Param(0), 0.0);
	// Rolling with the move: towards the right rolls clockwise.
	camera.Roll = Param(3) * (TransitionPi / 180.0) * (dir.x < -0.1 || (abs(dir.x) <= 0.1 && dir.y < 0.0) ? -1.0 : 1.0);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
