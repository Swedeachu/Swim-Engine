// Wiggle Shake (montage): a smooth handheld wiggle that builds into a violent shake on the
// cut and calms back to handheld, motion blurred throughout. Params: 0 intensity,
// 1 motion blur, 2 frequency (wiggles across the transition), 3 roll (degrees), 4 handheld
// (how much wiggle remains away from the cut).
#include "Transitions/TransitionCommon.slang"

struct WiggleCamera : IEditCamera
{
	float Amount;
	float Frequency;
	float Roll;
	float Handheld;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float violent = exp(-pow((t - 0.5) / 0.16, 2.0));
		// Fades in and out at the ends so the transition starts and ends on still frames.
		const float ends = smoothstep(0.0, 0.15, t) * smoothstep(1.0, 0.85, t);
		const float amp = Amount * lerp(Handheld, 1.0, violent) * ends;
		const float f = t * Frequency;
		// Two octaves: a slow sway plus a faster jitter.
		const float2 n = float2(TransitionShake(f, 1.0) + 0.5 * TransitionShake(f * 2.3, 4.0),
			TransitionShake(f, 2.0) + 0.5 * TransitionShake(f * 2.3, 5.0));
		shot.Offset = n * amp * 0.67;
		shot.Angle = TransitionShake(f * 0.8, 3.0) * Roll * lerp(Handheld, 1.0, violent) * ends;
		shot.Scale = 1.0 + amp * 1.8 + abs(shot.Angle) * 0.6;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	WiggleCamera camera;
	camera.Amount = 0.05 * intensity;
	camera.Frequency = max(Param(2), 1.0);
	camera.Roll = max(Param(3), 0.0) * (TransitionPi / 180.0) * intensity;
	camera.Handheld = saturate(Param(4));
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
