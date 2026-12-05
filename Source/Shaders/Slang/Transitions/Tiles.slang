// Tiles: the frame is a grid of squares, and in a wave across it each square opens out from
// its centre, turning as it grows, to show To. Params: 0 rows, 1 stagger, 2 angle (degrees,
// the direction the wave travels), 3 turn (degrees each tile turns as it opens), 4 softness
// (fraction of a tile).
#include "Transitions/TransitionCommon.slang"

float3 Transition(float2 uv, float p)
{
	const float rows = max(round(Param(0)), 1.0);
	const float stagger = clamp(Param(1), 0.0, 0.95);
	const float angle = Param(2) * (TransitionPi / 180.0);
	const float turn = Param(3) * (TransitionPi / 180.0);
	const float tile = 1.0 / rows; // In uv-height units.
	const float2 s = TransitionSquare(uv);
	const float2 grid = (s + float2(TransitionAspect(), 1.0) * 0.5) / tile;
	const float2 cell = floor(grid);
	const float2 local = (grid - cell - 0.5) * tile;
	// The wave: tiles whose centres lie further along the direction start later.
	const float2 dir = float2(cos(angle), sin(angle));
	const float2 centre = (cell + 0.5) * tile - float2(TransitionAspect(), 1.0) * 0.5;
	const float extent = 0.5 * (abs(dir.x) * TransitionAspect() + abs(dir.y));
	const float order = saturate(dot(centre, dir) / extent * 0.5 + 0.5);
	const float lp = TransitionEaseInOut(saturate((p - order * stagger) / (1.0 - stagger)));
	const float r = (1.0 - lp) * turn;
	const float2 rl = float2(cos(r) * local.x - sin(r) * local.y, sin(r) * local.x + cos(r) * local.y);
	const float halfSize = lp * tile * 0.5 * 1.02 + (lp > 0.999 ? tile : 0.0);
	const float d = max(abs(rl.x), abs(rl.y)) - halfSize;
	const float a = TransitionCoverage(d, clamp(Param(4), 0.0, 0.5) * tile);
	return lerp(SampleFrom(uv), SampleTo(uv), lp <= 0.0 ? 0.0 : a);
}
