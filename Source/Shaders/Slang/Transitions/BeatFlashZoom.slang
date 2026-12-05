// Flash Zoom (edit pack): a white flash hits on the beat with a bloom of the highlights,
// and To kicks in from a zoom that snaps back into place. Params: 0 intensity (zoom kick),
// 1 motion blur, 2 flash, 3-5 flash colour (linear).
#include "Transitions/TransitionCommon.slang"

struct FlashZoomCamera : IEditCamera
{
	float Kick;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		shot.Scale = t < 0.5 ? 1.0 + Kick * 0.4 * TransitionEaseInCubic(t * 2.0) : 1.0 + Kick * (1.0 - TransitionEaseOutExpo((t - 0.5) * 2.0));
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	FlashZoomCamera camera;
	camera.Kick = max(Param(0), 0.0) * 0.6;
	float3 color = EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
	// The flash: a steep rise into the beat and a fast decay.
	const float env = (p < 0.5 ? pow(saturate(p * 2.0), 16.0) : exp(-(p - 0.5) * 2.0 * 9.0)) * max(Param(2), 0.0);
	const float3 bloom = max(color - 0.45, 0.0) * 2.5;
	color = color * (1.0 + env * 3.0) + bloom * env + ParamColor(3) * env * 1.5;
	return TransitionRollOff(color, 0.6);
}
