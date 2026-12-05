// Warp Zoom (edit pack): the camera pushes into From as the lens bulges like a fisheye,
// cuts at the height of the warp, and To relaxes back flat as it pulls out. Params:
// 0 intensity (zoom), 1 motion blur, 2 bulge.
#include "Transitions/TransitionCommon.slang"

struct WarpZoomCamera : IEditCamera
{
	float Stops;
	float Bulge;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float e = t < 0.5 ? TransitionEaseInCubic(t * 2.0) : 1.0 - TransitionEaseOutBack((t - 0.5) * 2.0, 0.5);
		shot.Scale = exp2(Stops * e);
		shot.Bulge = Bulge * saturate(e);
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	WarpZoomCamera camera;
	camera.Stops = max(Param(0), 0.0) * 0.8;
	camera.Bulge = saturate(Param(2));
	return EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);
}
