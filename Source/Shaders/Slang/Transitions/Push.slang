// Push: To slides in and pushes From out of frame, the two joined edge to edge, on a smooth
// ease with motion blur that follows the speed and a soft shadow where To's edge leads.
// Params: 0 angle (degrees, 0: To enters from the right), 1 motion blur, 2 edge shadow,
// 3..6 the part of the screen that moves (left, top, width, height in pixels; no width: all of it).
#include "Transitions/TransitionCommon.slang"

static const int PushTaps = 24;

float4 PushArea()
{
	return Param(5) > 0.0 ? float4(Param(3), Param(4), Param(5), Param(6)) : float4(0.0, 0.0, TransitionSize());
}

float PushAspect()
{
	const float4 area = PushArea();
	return area.z / max(area.w, 1.0);
}

// The area's own 0..1 to the screen's, never a pixel outside it.
float2 PushPlace(float2 q)
{
	const float4 area = PushArea();
	return (area.xy + clamp(q * area.zw, 0.5, area.zw - 0.5)) / TransitionSize();
}

// Offset t along the push (0: From in place, 1: To in place); edges mirror for diagonals.
float3 PushSample(float2 uv, float2 offset, float t, float shadow)
{
	const float2 q = uv + offset * t;
	const float along = dot(q - 0.5, offset) / dot(offset, offset); // 0.5 at the seam.

	if (along < 0.5)
	{
		// From, darkened just ahead of To's edge.
		const float gap = (0.5 - along) * length(offset * float2(PushAspect(), 1.0));
		return SampleFrom(PushPlace(TransitionMirror(q))) * (1.0 - shadow * exp(-gap * 18.0));
	}

	return SampleTo(PushPlace(TransitionMirror(q - offset)));
}

float3 Transition(float2 uv, float p)
{
	const float4 area = PushArea();
	const float2 screen = uv;
	uv = (uv * TransitionSize() - area.xy) / area.zw;

	if (any(uv < 0.0) || any(uv > 1.0))
	{
		return SampleTo(screen);
	}

	const float angle = Param(0) * (TransitionPi / 180.0);
	const float2 d = float2(cos(angle) / PushAspect(), sin(angle));
	const float2 offset = d / max(max(abs(d.x), abs(d.y)), 1e-4);
	const float t = TransitionEaseInOut(p);
	const float speed = (TransitionEaseInOut(p + 0.01) - TransitionEaseInOut(p - 0.01)) / 0.02;
	const float shadow = saturate(Param(2)) * 0.6 * sin(p * TransitionPi);
	// Streak: the distance moved over about half a frame of a 0.6 s push.
	const float streak = speed * 0.035 * max(Param(1), 0.0);

	if (streak * length(offset * area.zw) < 0.75)
	{
		return PushSample(uv, offset, t, shadow);
	}

	float3 sum = 0.0;
	float weights = 0.0;
	const float jitter = TransitionJitter(screen);

	for (int i = 0; i < PushTaps; ++i)
	{
		const float k = (float(i) + jitter) / float(PushTaps) - 0.5;
		const float w = 1.0 - abs(k);
		sum += PushSample(uv, offset, t + k * streak, shadow) * w;
		weights += w;
	}

	return sum / weights;
}
