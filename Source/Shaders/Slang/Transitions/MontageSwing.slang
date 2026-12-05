// Camera Swing (montage): the camera turns on its axis through the cut, the picture swinging
// away in perspective with a turning blur, and To swings in from the other side. Params:
// 0 intensity, 1 motion blur, 2 vertical swing (tilt up/down instead of pan), 3 angle
// (degrees at the cut), 4 reverse.
#include "Transitions/TransitionCommon.slang"

struct SwingCamera : IEditCamera
{
	float2 Turn;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = EditSwipeCurve(t, 3.0) - (t >= 0.5 ? 1.0 : 0.0);
		shot.Tilt = Turn * s * 2.0;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float angle = max(Param(3), 0.0) * (TransitionPi / 180.0) * max(Param(0), 0.0) * (Param(4) > 0.5 ? -1.0 : 1.0);
	SwingCamera camera;
	camera.Turn = Param(2) > 0.5 ? float2(0.0, angle) : float2(angle, 0.0);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
