// Flare Hit (montage): an optical flare sweeps across the frame (hot core, long anamorphic
// streak, starburst and ghosts) and bursts into a glow on the cut, over a slight push.
// Params: 0 intensity, 1 motion blur, 2-4 flare colour (linear), 5 glow burst.
#include "Transitions/TransitionCommon.slang"

struct FlareHitCamera : IEditCamera
{
	float Push;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		shot.Scale = t < 0.5 ? 1.0 + Push * TransitionEaseInCubic(t * 2.0) : 1.0 + Push * (1.0 - TransitionEaseOutExpo((t - 0.5) * 2.0));
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	const float intensity = max(Param(0), 0.0);
	const float3 tint = ParamColor(2);
	FlareHitCamera camera;
	camera.Push = 0.06 * intensity;
	float3 color = EditRender(camera, uv, p, max(Param(1), 0.0) * 0.05);

	// Glow burst on the cut: an exposure lift plus a bloom of the highlights.
	const float burst = exp(-abs(p - 0.5) * 14.0) * max(Param(5), 0.0) * intensity;

	if (burst > 1e-3)
	{
		color = color * (1.0 + burst * 1.5) + EditBloom(uv, 0.07, 0.35, p >= 0.5) * burst * 4.0 * lerp(1.0, tint, 0.5);
	}

	// The flare source crosses the upper third, fastest on the cut.
	const float aspect = TransitionAspect();
	const float2 s = TransitionSquare(uv);
	const float2 source = float2(lerp(-0.6, 0.6, EditSwipeCurve(p, 2.5)) * aspect, -0.14);
	const float2 rel = s - source;
	const float r = length(rel);
	const float visible = pow(sin(p * TransitionPi), 2.0) * intensity;
	const float core = exp(-r * r / 0.0015) * 2.5 + exp(-r / 0.09) * 0.6;
	const float streak = exp(-pow(rel.y / 0.005, 2.0)) * exp(-abs(rel.x) / (0.6 * aspect)) * 1.4;
	// Starburst: thin spikes around the core.
	const float a = atan2(rel.y, rel.x);
	const float spikes = pow(abs(cos(a * 3.0)), 60.0) * exp(-r / 0.12) * 0.8;
	// Ghosts along the line through the centre.
	float3 ghosts = 0.0;

	[unroll]
	for (int i = 0; i < 4; ++i)
	{
		const float k = -0.35 - 0.4 * float(i);
		const float size = 0.03 + 0.025 * float(i);
		const float g = length(s - source * k) / size;
		const float ring = exp(-pow((g - 1.0) * 5.0, 2.0));
		const float3 hueShift = float3(0.6 + 0.4 * sin(float(i) * 1.7), 0.8, 0.6 + 0.4 * cos(float(i) * 2.3));
		ghosts += hueShift * (smoothstep(1.1, 0.5, g) * 0.06 + ring * 0.05);
	}

	const float3 light = tint * (core + spikes) + lerp(tint, float3(0.55, 0.75, 1.0), 0.6) * streak + ghosts * tint * 2.0 +
		float3(1.0, 0.97, 0.9) * core * 0.5;
	color += light * visible;
	return TransitionRollOff(color, 0.7);
}
