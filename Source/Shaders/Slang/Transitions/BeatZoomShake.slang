// Zoom Shake (edit pack): a zoom punch into the cut, then a hard shake and roll that dies
// away on To, with an RGB split that flares on the beat. Params: 0 intensity, 1 motion
// blur, 2 shake, 3 RGB split.
#include "Transitions/TransitionCommon.slang"

struct ZoomShakeCamera : IEditCamera
{
	float Stops;
	float Shake;
	float Split;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float e = t < 0.5 ? TransitionEaseInExpo(t * 2.0) : 1.0 - TransitionEaseOutExpo((t - 0.5) * 2.0);
		shot.Scale = exp2(Stops * e);
		// The shake kicks in on the cut and decays; a little builds up just before it.
		const float env = t < 0.5 ? pow(saturate(t * 2.0), 6.0) * 0.4 : exp(-(t - 0.5) * 2.0 * 5.0);
		const float amount = Shake * env;
		shot.Offset = float2(TransitionShake(t * 22.0, 1.0), TransitionShake(t * 22.0, 2.0)) * amount;
		shot.Angle = TransitionShake(t * 16.0, 3.0) * amount * 1.5;
		shot.Scale *= 1.0 + amount * 2.5; // Keeps the edges covered.
		shot.Split = Split * exp(-abs(t - 0.5) * 14.0);
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	ZoomShakeCamera camera;
	camera.Stops = intensity * 0.9;
	camera.Shake = max(Param(2), 0.0) * 0.035 * intensity;
	camera.Split = max(Param(3), 0.0) * 0.03 * intensity;
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
