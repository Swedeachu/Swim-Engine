// Glitch Zoom (edit pack): a zoom punch that breaks up on the beat: bands of the picture
// tear sideways and the colour channels slip, then To snaps clean. Params: 0 intensity,
// 1 motion blur, 2 tear, 3 RGB split.
#include "Transitions/TransitionCommon.slang"

struct GlitchZoomCamera : IEditCamera
{
	float Stops;
	float Tear;
	float Split;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float e = t < 0.5 ? TransitionEaseInExpo(t * 2.0) : 1.0 - TransitionEaseOutExpo((t - 0.5) * 2.0);
		shot.Scale = exp2(Stops * e);
		const float env = exp(-abs(t - 0.5) * 9.0);
		shot.Tear = float2(Tear * env, 0.4 * saturate(Tear * 4.0) * env);
		shot.Split = Split * env;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	GlitchZoomCamera camera;
	camera.Stops = intensity * 0.9;
	camera.Tear = max(Param(2), 0.0) * 0.12 * intensity;
	camera.Split = max(Param(3), 0.0) * 0.025 * intensity;
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
