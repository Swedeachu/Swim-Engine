// Rotation Zoom (edit pack): the camera rolls and pushes in through the cut in one move,
// fastest on the beat, and To unwinds out of it with a slight overshoot. Params:
// 0 intensity (zoom), 1 motion blur, 2 turn (degrees across the move), 3 counter-clockwise.
#include "Transitions/TransitionCommon.slang"

struct RotationZoomCamera : IEditCamera
{
	float Turn;
	float Zoom;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		// s: 0..1 over the whole move, with To settling past its mark and back.
		const float s = t < 0.5 ? 0.5 * TransitionEaseInExpo(t * 2.0) : 0.5 + 0.5 * TransitionEaseOutBack((t - 0.5) * 2.0, 0.6);
		shot.Angle = (s - (t >= 0.5 ? 1.0 : 0.0)) * Turn;
		shot.Scale = 1.0 + Zoom * sin(saturate(s) * TransitionPi);
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	RotationZoomCamera camera;
	camera.Turn = Param(2) * (TransitionPi / 180.0) * (Param(3) > 0.5 ? -1.0 : 1.0);
	camera.Zoom = max(Param(0), 0.0) * 0.8;
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
