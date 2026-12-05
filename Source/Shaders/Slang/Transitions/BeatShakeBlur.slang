// Shake Blur (edit pack): a hard, jerky camera shake around the cut, each jolt streaked by a
// directional blur that follows it. Params: 0 intensity, 1 motion blur, 2 frequency (jolts
// across the transition), 3 roll (degrees).
#include "Transitions/TransitionCommon.slang"

struct ShakeBlurCamera : IEditCamera
{
	float Amount;
	float Frequency;
	float Roll;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float env = exp(-pow((t - 0.5) / 0.2, 2.0));
		const float f = t * Frequency;
		// Sharpened noise: snaps between positions instead of floating.
		float2 n = float2(TransitionShake(f, 1.0), TransitionShake(f, 2.0));
		n = sign(n) * sqrt(abs(n));
		shot.Offset = n * Amount * env;
		shot.Angle = TransitionShake(f * 0.9, 3.0) * Roll * env;
		shot.Scale = 1.0 + (Amount * 2.2 + Roll) * env;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	ShakeBlurCamera camera;
	camera.Amount = 0.05 * intensity;
	camera.Frequency = max(Param(2), 1.0);
	camera.Roll = max(Param(3), 0.0) * (TransitionPi / 180.0) * intensity;
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
