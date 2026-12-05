// Velocity Slide (edit pack): the camera whips across, From accelerating out and To flying
// in from the same direction (edges mirrored) with a heavy streak, cutting on the beat and
// stopping with a bounce. Params: 0 intensity (distance, frames), 1 motion blur,
// 2 direction (degrees, 0: To enters from the right; 90: from below), 3 bounce.
#include "Transitions/TransitionCommon.slang"

struct VelocitySlideCamera : IEditCamera
{
	float2 Travel; // Camera travel from From's rest to the cut, square units.
	float Bounce;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float e = t < 0.5 ? TransitionEaseInExpo(t * 2.0) : TransitionEaseOutBack((t - 0.5) * 2.0, Bounce) - 1.0;
		shot.Offset = Travel * e;
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float angle = Param(2) * (TransitionPi / 180.0);
	const float2 dir = float2(cos(angle), sin(angle));
	// One frame along the direction.
	const float frame = abs(dir.x) * TransitionAspect() + abs(dir.y);
	VelocitySlideCamera camera;
	camera.Travel = dir * frame * max(Param(0), 0.0);
	camera.Bounce = max(Param(3), 0.0);
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
