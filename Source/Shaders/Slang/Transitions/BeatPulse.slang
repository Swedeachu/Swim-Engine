// Pulse (edit pack): a beat hit: the frame leans in slightly, then To lands with a quick
// scale pump and a flash of exposure that springs back, blurred by the jump. Params:
// 0 intensity, 1 motion blur, 2 bounce.
#include "Transitions/TransitionCommon.slang"

struct PulseCamera : IEditCamera
{
	float Pump;
	float Bounce;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		shot.Scale = t < 0.5 ? 1.0 + Pump * 0.15 * TransitionEaseInCubic(t * 2.0)
							 : 1.0 + Pump * (1.0 - TransitionEaseOutBack(saturate((t - 0.5) * 2.0 * 1.6), Bounce));
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	PulseCamera camera;
	camera.Pump = 0.25 * intensity;
	camera.Bounce = max(Param(2), 0.0);
	const float3 color = EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
	const float lift = p < 0.5 ? 0.0 : 0.3 * intensity * exp(-(p - 0.5) * 2.0 * 8.0);
	return TransitionRollOff(color * (1.0 + lift), 0.8);
}
