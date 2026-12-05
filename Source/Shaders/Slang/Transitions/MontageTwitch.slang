// Twitch (montage): around the cut the picture jolts between random positions, scales,
// exposures and colour casts, one jolt every few frames, each jump smeared by the shutter.
// Params: 0 intensity, 1 motion blur, 2 jolts (how many across the window), 3 light,
// 4 colour, 5 window (fraction of the duration the jolts span).
#include "Transitions/TransitionCommon.slang"

struct TwitchCamera : IEditCamera
{
	float Intensity;
	float Jolts;
	float Light;
	float Colour;
	float Window;

	EditShot Shot(float t)
	{
		EditShot shot = EditShotIdentity();
		const float start = 0.5 - Window * 0.5;
		const float local = (t - start) / Window;

		if (local < 0.0 || local >= 1.0)
		{
			return shot;
		}

		const uint jolt = uint(local * Jolts);
		// Strongest around the cut.
		const float centre = (float(jolt) + 0.5) / Jolts;
		const float mag = Intensity * (1.0 - abs(centre - 0.5));
		const float r0 = TransitionHash(jolt, 11u) - 0.5;
		const float r1 = TransitionHash(jolt, 23u) - 0.5;
		const float r2 = TransitionHash(jolt, 37u);
		const float r3 = TransitionHash(jolt, 41u);
		shot.Offset = float2(r0, r1) * 0.12 * mag;
		shot.Scale = 1.0 + (0.04 + 0.16 * r2) * mag;
		shot.Angle = (r3 - 0.5) * 0.08 * mag;
		// Light: some jolts flash bright, some dip; colour: a random cast of equal brightness.
		const float exposure = 1.0 + Light * mag * (r2 > 0.6 ? 1.2 * r3 : -0.35 * r3);
		const float hue = TransitionHash(jolt, 53u);
		float3 cast = 0.5 + 0.5 * cos(2.0 * TransitionPi * (hue + float3(0.0, 0.333, 0.667)));
		cast /= max(TransitionLuminance(cast), 0.2);
		shot.Tint = exposure * lerp(1.0, min(cast, 2.5), saturate(Colour * mag * 0.35));
		return shot;
	}
};

float3 Transition(float2 uv, float p)
{
	TwitchCamera camera;
	camera.Intensity = max(Param(0), 0.0);
	camera.Jolts = max(round(Param(2)), 1.0);
	camera.Light = max(Param(3), 0.0);
	camera.Colour = max(Param(4), 0.0);
	camera.Window = clamp(Param(5), 0.05, 1.0);
	return TransitionRollOff(EditRender(camera, uv, p, max(Param(1), 0.0) * 0.03), 0.85);
}
