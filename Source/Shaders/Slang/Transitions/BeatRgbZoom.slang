// RGB Split Zoom (edit pack): a zoom punch where the colour channels zoom at different
// rates, tearing into red and blue fringes that are widest on the beat. Params:
// 0 intensity (zoom), 1 motion blur, 2 RGB split.
#include "Transitions/TransitionCommon.slang"

struct RgbZoomCamera : IEditCamera
{
	float Stops;
	float Split;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float e = t < 0.5 ? TransitionEaseInExpo(t * 2.0) : 1.0 - TransitionEaseOutExpo((t - 0.5) * 2.0);
		shot.Scale = exp2(Stops * e);
		shot.Split = Split * exp(-abs(t - 0.5) * 9.0);
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	RgbZoomCamera camera;
	camera.Stops = intensity * 0.9;
	camera.Split = max(Param(2), 0.0) * 0.06 * max(intensity, 0.3);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
