// Spin 360 (edit pack): a full camera roll through the cut, fastest on the beat, with the
// rotational blur that speed brings and a zoom that keeps the corners filled. Params:
// 0 intensity (turns), 1 motion blur, 2 zoom, 3 counter-clockwise.
#include "Transitions/TransitionCommon.slang"

struct Spin360Camera : IEditCamera
{
	float Turn;
	float Zoom;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = TransitionPanCurve(t);
		shot.Angle = (s - (t >= 0.5 ? 1.0 : 0.0)) * Turn;
		shot.Scale = 1.0 + Zoom * sin(s * TransitionPi);
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	Spin360Camera camera;
	camera.Turn = max(Param(0), 0.0) * 2.0 * TransitionPi * (Param(3) > 0.5 ? -1.0 : 1.0);
	camera.Zoom = max(Param(2), 0.0);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
