// 3D Shake (edit pack): an earthquake hit: the camera jolts, rolls and tilts in perspective,
// motion blurred, strongest on the cut and dying away after it. Params: 0 intensity,
// 1 motion blur, 2 frequency (jolts across the transition), 3 tilt (degrees).
#include "Transitions/TransitionCommon.slang"

struct EarthquakeCamera : IEditCamera
{
	float Amount;
	float Frequency;
	float Tilt;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		// Fast build into the cut, longer decay after it.
		const float d = t - 0.5;
		const float env = exp(-pow(d / (d < 0.0 ? 0.12 : 0.22), 2.0));
		const float f = t * Frequency;
		shot.Offset = float2(TransitionShake(f, 1.0), TransitionShake(f, 2.0)) * Amount * env;
		shot.Angle = TransitionShake(f * 0.8, 3.0) * Amount * env * 1.2;
		shot.Tilt = float2(TransitionShake(f * 0.7, 4.0), TransitionShake(f * 0.7, 5.0)) * Tilt * env;
		shot.Scale = 1.0 + (Amount * 2.5 + Tilt * 1.5) * env;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	EarthquakeCamera camera;
	camera.Amount = 0.04 * intensity;
	camera.Frequency = max(Param(2), 1.0);
	camera.Tilt = max(Param(3), 0.0) * (TransitionPi / 180.0) * intensity;
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
