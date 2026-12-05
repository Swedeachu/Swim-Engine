// Shake Swipe (montage): a smooth swipe whose landing on To hits with a shake and roll that
// decay as it settles. Params: 0 intensity (distance, frames), 1 motion blur,
// 2 direction (0-7), 3 shake.
#include "Transitions/TransitionCommon.slang"

struct ShakeSwipeCamera : IEditCamera
{
	float2 Travel;
	float Shake;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float s = EditSwipeCurve(t, 4.0) - (t >= 0.5 ? 1.0 : 0.0);
		shot.Offset = -Travel * s;
		const float env = t < 0.5 ? 0.0 : exp(-(t - 0.5) * 2.0 * 5.0) * smoothstep(0.5, 0.56, t);
		const float amount = Shake * env;
		shot.Offset += float2(TransitionShake(t * 24.0, 1.0), TransitionShake(t * 24.0, 2.0)) * amount;
		shot.Angle = TransitionShake(t * 18.0, 3.0) * amount * 1.5;
		shot.Scale = 1.0 + amount * 2.5;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float2 dir = EditDirection8(Param(2));
	const float intensity = max(Param(0), 0.0);
	ShakeSwipeCamera camera;
	camera.Travel = dir * EditFrameAlong(dir) * intensity;
	camera.Shake = max(Param(3), 0.0) * 0.035 * max(intensity, 0.3);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
