// Data Mosh: the cut drops its key frame, so To's motion drags From's pixels around in blocks
// (with To's edges bleeding through as residue), until blocks refresh to the clean To one by
// one. Params: 0 amount (how far the blocks drag, fraction of the height), 1 block size
// (pixels at 1080p), 2 residue.
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float amount = max(Param(0), 0.0);
	const float blockPixels = max(round(Param(1) * TransitionSize().y / 1080.0), 2.0);
	const float2 block = blockPixels / TransitionSize();
	const float2 cell = floor(uv / block);
	const uint2 id = uint2(int2(cell) + 4096);

	if (p < 0.3)
	{
		return SampleFrom(uv);
	}

	// Motion: smooth over the blocks (neighbours move together), constant inside one.
	const float2 field = cell * block * float2(TransitionAspect(), 1.0) * 1.5;
	float2 flow = float2(TransitionNoise(field + 4.1), TransitionNoise(field + 19.7)) - 0.5;
	flow *= 2.0 * amount / float2(TransitionAspect(), 1.0);
	// Blocks refresh to the clean picture at random moments in the second half.
	// Whole regions refresh together (as when the encoder sends new blocks), with ragged edges.
	const float region = TransitionNoise(cell * block * float2(TransitionAspect(), 1.0) * 4.0 + 40.0);
	const float refresh = 0.55 + 0.4 * saturate(region * 0.85 + TransitionHash(id.x * 13u + 7u, id.y) * 0.15);

	if (p >= refresh)
	{
		return SampleTo(uv);
	}

	// The drag accumulates while the motion keeps being applied to the stale picture.
	const float drag = smoothstep(0.3, 1.0, p) * 3.0;
	const float2 stale = TransitionMirror(uv - flow * drag);
	float3 color = SampleFrom(stale);
	// Residue: To's frame-to-frame difference drawn on top (its edges, as in a P-frame).
	const float3 residue = SampleTo(uv) - SampleTo(TransitionMirror(uv - flow * 0.15));
	const float fade = smoothstep(0.3, 0.45, p);
	color = max(color + residue * max(Param(2), 0.0) * 2.0 * fade, 0.0);
	// Colour from the new picture creeps into the stale blocks.
	const float3 to = SampleTo(stale);
	const float bleed = smoothstep(0.4, 0.95, p) * 0.5;
	const float l = TransitionLuminance(color);
	color = lerp(color, to * (l / max(TransitionLuminance(to), 1e-3)), bleed * 0.6);
	return color;
}
