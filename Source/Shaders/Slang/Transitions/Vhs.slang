// VHS: the tape loses tracking: lines wobble, a noisy tracking band rolls through, colour
// bleeds sideways, the picture rolls vertically past a black bar onto To, and the tape
// steadies. Params: 0 amount, 1 roll (vertical roll on the change), 2 noise, 3 colour bleed.
#include "Transitions/TransitionCommon.slang"

static const int VhsBleedTaps = 6;

float3 VhsToYiq(float3 c)
{
	return float3(dot(c, float3(0.299, 0.587, 0.114)), dot(c, float3(0.596, -0.274, -0.322)), dot(c, float3(0.211, -0.523, 0.312)));
}

float3 VhsFromYiq(float3 c)
{
	return float3(dot(c, float3(1.0, 0.956, 0.621)), dot(c, float3(1.0, -0.272, -0.647)), dot(c, float3(1.0, -1.106, 1.703)));
}

float3 Transition(float2 uv, float p)
{
	const float env = pow(sin(p * TransitionPi), 0.7) * max(Param(0), 0.0);
	const float t = TransitionTime();
	const float line = floor(uv.y * 480.0); // Tape lines, whatever the output size.
	const uint frame = uint(t * 30.0);

	// Line wobble, plus the tracking band (a few % of the height) rolling down.
	float x = uv.x + (TransitionNoise(float2(line * 0.15, t * 9.0)) - 0.5) * 0.006 * env;
	const float bandY = frac(t * 0.7 + 0.3);
	const float inBand = exp(-pow((uv.y - bandY) / 0.035, 2.0)) * env;
	x += (TransitionHash(uint(line), frame) - 0.5) * 0.05 * inBand;
	// Head switching: the bottom lines skew sideways.
	x += smoothstep(0.955, 1.0, uv.y) * 0.03 * (0.4 + env);

	// Vertical roll: the picture slides up past a black bar onto To.
	const float rollAmount = saturate(Param(1));
	const float roll = smoothstep(0.3, 0.7, p);
	const float gap = 0.06;
	float y = uv.y + roll * (1.0 + gap) * rollAmount;
	bool to = rollAmount < 0.5 ? p >= 0.5 : false;
	bool bar = false;

	if (rollAmount >= 0.5 && y >= 1.0)
	{
		bar = y < 1.0 + gap;
		y -= 1.0 + gap;
		to = true;
	}

	float3 color = 0.0;

	if (!bar)
	{
		// Luma from the centre tap; chroma smeared to the right over several taps.
		const float2 q = float2(frac(x), y);
		const float3 centre = VhsToYiq(TransitionToDisplay(TransitionSample(q, to)));
		float2 chroma = 0.0;
		const float bleed = max(Param(3), 0.0) * (0.004 + 0.01 * env);

		for (int i = 0; i < VhsBleedTaps; ++i)
		{
			const float k = (float(i) + 0.5) / float(VhsBleedTaps);
			chroma += VhsToYiq(TransitionToDisplay(TransitionSample(float2(frac(x - bleed * k * 2.0), y), to))).yz;
		}

		chroma /= float(VhsBleedTaps);
		const float3 yiq = float3(centre.x, lerp(centre.yz, chroma, saturate(Param(3))) * (1.0 - 0.25 * env));
		color = TransitionToLinear(saturate(VhsFromYiq(yiq)));
	}

	// Snow: fine noise all over, stronger in the band and on the bar.
	const float snow = TransitionHash(float2(floor(uv.x * 640.0), line) + float(frame & 255u) * 1.7);
	const float noise = max(Param(2), 0.0) * (0.04 * env + inBand * 0.8 + (bar ? 0.3 : 0.0));
	color = lerp(color, snow * snow, saturate(noise * step(0.55, snow) + noise * 0.3));
	// Faint scan lines.
	return color * (1.0 - 0.1 * env * (0.5 + 0.5 * sin(uv.y * TransitionSize().y * TransitionPi * 0.5)));
}
