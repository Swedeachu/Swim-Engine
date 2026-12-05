// Pixelate: the picture breaks down into ever larger blocks in steps, the blocks switch to
// To in a scatter at the coarsest point, and the blocks shrink back to a sharp picture.
// Params: 0 largest block (fraction of the height), 1 steps (0: smooth growth).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float largest = max(Param(0) * TransitionSize().y, 1.0);
	const float steps = max(round(Param(1)), 0.0);
	float e = pow(sin(p * TransitionPi), 1.5);

	if (steps > 0.0)
	{
		e = ceil(e * steps - 0.01) / steps;
	}

	// Block size in pixels grows geometrically (each step looks like the same jump).
	const float block = max(round(exp2(log2(largest) * e)), 1.0);
	const float2 pixel = uv * TransitionSize() - TransitionSize() * 0.5; // Blocks centred on the screen.
	const float2 cell = floor(pixel / block);
	const float2 centre = ((cell + 0.5) * block + TransitionSize() * 0.5) / TransitionSize();
	const float roll = TransitionHash(uint(int(cell.x) + 8192), uint(int(cell.y) + 8192));
	const bool to = roll < smoothstep(0.4, 0.6, p);

	if (block <= 1.0)
	{
		return p < 0.5 ? SampleFrom(uv) : SampleTo(uv);
	}

	// Four taps average each block, so large blocks show its colour rather than one pixel's.
	const float2 o = block * 0.25 / TransitionSize();
	float3 c = TransitionSample(centre + float2(-o.x, -o.y), to);
	c += TransitionSample(centre + float2(o.x, -o.y), to);
	c += TransitionSample(centre + float2(-o.x, o.y), to);
	c += TransitionSample(centre + float2(o.x, o.y), to);
	return c * 0.25;
}
