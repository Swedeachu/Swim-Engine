// Pixel sorting (Engine::ScreenLooks): along a direction, a pixel whose brightness is inside
// [Lower, Upper] (and whose render mask layer is selected) belongs to a run of such pixels;
// the run is replaced by its colours ordered from dark to bright. A real sort per run is too
// slow per pixel, so the run is approximated by a gradient through its darkest, average and
// brightest colours (16 samples along it), which keeps the look of sorted streaks. The run's
// ends are found by marching up to Length pixels each way.
#include "Looks/LookCommon.slang"

struct LookSortConstants
{
	uint4 Size;	  // xy: frame size; z: layer set; w: 1 when Mask is valid.
	float4 Sort;  // Lower, upper, longest run (pixels), amount.
	float4 Dir;	  // xy: unit direction (pixels); z: 1 = bright to dark.
};

[[vk::push_constant]] ConstantBuffer<LookSortConstants> Constants;

[[vk::binding(0, 0)]] Texture2D<float4> Color;
[[vk::binding(1, 0)]] Texture2D<uint> Mask;
[[vk::binding(2, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> Output;

static const int SortMarch = 48;
static const int SortSamples = 16;

float3 Encoded(int2 p)
{
	return Color.Load(int3(clamp(p, int2(0, 0), int2(Constants.Size.xy) - 1), 0)).rgb;
}

bool InRun(float2 at)
{
	const int2 p = int2(floor(at));

	if (any(p < 0) || any(p >= int2(Constants.Size.xy)))
	{
		return false;
	}

	if (Constants.Size.w != 0u && LookInMask(Mask.Load(int3(p, 0)), Constants.Size.z) == 0.0)
	{
		return false;
	}

	const float l = LookLuma(Encoded(p));
	return l >= Constants.Sort.x && l <= Constants.Sort.y;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= Constants.Size.xy))
	{
		return;
	}

	const float4 frame = Color.Load(int3(id.xy, 0));
	const float2 centre = float2(id.xy) + 0.5;

	if (!InRun(centre))
	{
		Output[id.xy] = frame;
		return;
	}

	const float2 dir = Constants.Dir.xy;
	const float step = max(Constants.Sort.z / float(SortMarch), 1.0);
	float back = 0.0;
	float ahead = 0.0;

	for (int i = 1; i <= SortMarch && InRun(centre - dir * (back + step)); ++i)
	{
		back += step;
	}

	for (int i = 1; i <= SortMarch && InRun(centre + dir * (ahead + step)); ++i)
	{
		ahead += step;
	}

	const float span = back + ahead;

	if (span < 2.0)
	{
		Output[id.xy] = frame;
		return;
	}

	float3 darkest = frame.rgb;
	float3 brightest = frame.rgb;
	float low = 2.0;
	float high = -1.0;
	float3 mean = 0.0;

	for (int s = 0; s < SortSamples; ++s)
	{
		const float k = (float(s) + 0.5) / float(SortSamples);
		const float3 c = Encoded(int2(floor(centre + dir * (k * span - back))));
		const float l = LookLuma(c);
		mean += LookToLinear(c);

		if (l < low)
		{
			low = l;
			darkest = c;
		}

		if (l > high)
		{
			high = l;
			brightest = c;
		}
	}

	mean = LookToDisplay(mean / float(SortSamples));
	float t = back / span;
	t = Constants.Dir.z > 0.5 ? 1.0 - t : t;
	const float3 sorted = t < 0.5 ? lerp(darkest, mean, t * 2.0) : lerp(mean, brightest, t * 2.0 - 1.0);
	Output[id.xy] = float4(lerp(frame.rgb, sorted, Constants.Sort.w), frame.a);
}
