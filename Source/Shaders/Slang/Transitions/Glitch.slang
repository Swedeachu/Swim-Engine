// Glitch: the picture breaks into displaced slices and blocks with an RGB split and
// scan lines, flickering between From and To around the middle. Params: 0 amount, 1 block
// size (fraction of the height), 2 RGB split (fraction of the width).
#include "Transitions/TransitionCommon.slang"

float3 GlitchSample(float2 uv, bool to)
{
	return to ? SampleTo(uv) : SampleFrom(uv);
}

float3 Transition(float2 uv, float p)
{
	const float amount = max(Param(0), 0.0);
	const float block = clamp(Param(1), 0.005, 0.5);
	const float split = max(Param(2), 0.0);
	const float strength = pow(sin(p * TransitionPi), 0.6) * amount;
	// New glitches 24 times a second (and per frame of progress when paused).
	const uint step = uint(TransitionTime() * 24.0) * 7919u + uint(p * 40.0);

	// Horizontal slices of random height, some shifted sideways.
	const float rowHeight = block * lerp(0.4, 1.6, TransitionHash(uint(uv.y / block), step));
	const uint row = uint(uv.y / rowHeight);
	const float rowRoll = TransitionHash(row, step ^ 0x51u);
	float2 q = uv;

	if (rowRoll < 0.35 * strength)
	{
		q.x += (TransitionHash(row, step ^ 0xa7u) - 0.5) * 0.25 * strength;
	}

	// Blocks: which picture shows (To spreads through the blocks around the middle).
	const float2 cell = floor(uv / float2(block * 2.5 / TransitionAspect(), block));
	const float cellRoll = TransitionHash(uint(cell.x) * 131u + uint(cell.y), step ^ 0x3cu);
	const float switchAt = smoothstep(0.3, 0.7, p);
	const bool to = cellRoll < switchAt || (p > 0.5 && rowRoll < 0.1 * strength && switchAt > 0.2);
	const bool corrupt = TransitionHash(uint(cell.x) * 17u + uint(cell.y), step ^ 0x77u) < 0.06 * strength;

	if (corrupt)
	{
		q = (cell + 0.5) * float2(block * 2.5 / TransitionAspect(), block) + (TransitionHash(row, step) - 0.5) * 0.1;
	}

	// RGB split: red and blue pulled apart along the row's shift.
	const float2 offset = float2(split * strength * (0.5 + rowRoll), 0.0);
	float3 color;
	color.r = GlitchSample(q + offset, to).r;
	color.g = GlitchSample(q, to).g;
	color.b = GlitchSample(q - offset, to).b;

	if (corrupt)
	{
		color = floor(TransitionToDisplay(color) * 4.0) / 4.0; // Posterized block.
		color = TransitionToLinear(cellRoll > 0.5 ? color : 1.0 - color);
	}

	// Scan lines and a little digital noise.
	const float scan = 1.0 - 0.18 * strength * (0.5 + 0.5 * sin(uv.y * TransitionSize().y * TransitionPi * 0.5));
	const float noise = (TransitionHash(uv * TransitionSize() + float(step & 1023u)) - 0.5) * 0.12 * strength;
	return max(color * scan + noise, 0.0);
}
