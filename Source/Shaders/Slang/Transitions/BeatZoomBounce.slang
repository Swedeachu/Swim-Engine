// Zoom Bounce (edit pack): a quick zoom into From, and To lands on the beat already zoomed
// in, then springs back with an elastic bounce that rings out. Params: 0 intensity,
// 1 motion blur, 2 bounces, 3 springiness (how long the ringing lasts).
#include "Transitions/TransitionCommon.slang"

struct ZoomBounceCamera : IEditCamera
{
	float Stops;
	float Bounces;
	float Damping;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float e = t < 0.5 ? TransitionEaseInExpo(t * 2.0) : 1.0 - TransitionEaseOutElastic((t - 0.5) * 2.0, Bounces, Damping);
		shot.Scale = exp2(Stops * e);
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	ZoomBounceCamera camera;
	camera.Stops = max(Param(0), 0.0) * 0.8;
	camera.Bounces = clamp(Param(2), 0.5, 6.0);
	camera.Damping = lerp(9.0, 2.0, saturate(Param(3)));
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
