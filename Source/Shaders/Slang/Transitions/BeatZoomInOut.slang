// Smooth Zoom In-Out (edit pack): the camera rushes into From, cuts on the beat at the peak
// of the zoom, and pulls back out of To, overshooting a touch and settling. Params:
// 0 intensity, 1 motion blur, 2 overshoot, 3-4 centre (uv).
#include "Transitions/TransitionCommon.slang"

struct ZoomInOutCamera : IEditCamera
{
	float Stops; // log2 of the magnification at the cut.
	float Overshoot;
	float2 Centre;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float e = t < 0.5 ? TransitionEaseInCubic(t * 2.0) : 1.0 - TransitionEaseOutBack((t - 0.5) * 2.0, Overshoot);
		EditZoomAbout(shot, exp2(Stops * e), Centre);
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	ZoomInOutCamera camera;
	camera.Stops = max(Param(0), 0.0) * 1.2;
	camera.Overshoot = max(Param(2), 0.0);
	camera.Centre = float2(Param(3), Param(4));
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
