// S-Shake (montage): the camera snaps back and forth a set number of times per transition,
// each position held for a frame and smeared into the next, with a slight alternating roll;
// it builds into the cut and swings out after it. Params: 0 intensity, 1 motion blur,
// 2 frames (snaps across the transition), 3 roll (degrees).
#include "Transitions/TransitionCommon.slang"

struct SShakeCamera : IEditCamera
{
	float Amount;
	float Frames;
	float Roll;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float d = t - 0.5;
		const float env = exp(-pow(d / (d < 0.0 ? 0.14 : 0.24), 2.0)) * smoothstep(0.0, 0.1, t) * smoothstep(1.0, 0.9, t);
		const float n = floor(saturate(t) * Frames);
		const float flip = fmod(n, 2.0) < 1.0 ? 1.0 : -1.0;
		const uint id = uint(n);
		// Mostly sideways snaps, a little vertical, each a slightly different size.
		const float2 dir = normalize(float2(1.0, (TransitionHash(id, 5u) - 0.5) * 0.8));
		shot.Offset = dir * flip * (0.7 + 0.3 * TransitionHash(id, 9u)) * Amount * env;
		shot.Angle = flip * Roll * env;
		shot.Scale = 1.0 + Amount * env * 2.2 + Roll * env * 0.6;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	SShakeCamera camera;
	camera.Amount = 0.04 * intensity;
	camera.Frames = max(round(Param(2)), 2.0);
	camera.Roll = max(Param(3), 0.0) * (TransitionPi / 180.0) * intensity;
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.04);
}
