#include "Engine/Systems/Replay/ReplayMotion.h"

#include "Engine/Systems/Replay/EditPlayer.h"

#include <algorithm>
#include <cmath>

namespace Swim::Replay
{

	namespace
	{

		double Sign(double v)
		{
			return v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0);
		}

		// Steffen's slope at a knot between a segment of slope a over length ha and one of
		// slope b over hb: zero at a turn, never steeper than twice the shallower side.
		double KnotSlope(double a, double ha, double b, double hb)
		{
			const double p = (a * hb + b * ha) / (ha + hb);
			return (Sign(a) + Sign(b)) * std::min({ std::abs(a), std::abs(b), 0.5 * std::abs(p) });
		}

	} // namespace

	Vec3 SmoothPosition(
		const Vec3* before, const Vec3& from, const Vec3& to, const Vec3* after, const std::array<double, 4>& times, float alpha)
	{
		const double h = times[2] - times[1];
		const double u = std::clamp(static_cast<double>(alpha), 0.0, 1.0);

		if (!(h > 0.0) || !std::isfinite(h))
		{
			return Animation::Lerp(from, to, static_cast<float>(u));
		}

		const double h0 = times[1] - times[0];
		const double h2 = times[3] - times[2];
		const bool hasBefore = before && h0 > 0.0 && std::isfinite(h0);
		const bool hasAfter = after && h2 > 0.0 && std::isfinite(h2);
		const double u2 = u * u;
		const double u3 = u2 * u;
		const double h00 = 2.0 * u3 - 3.0 * u2 + 1.0;
		const double h10 = u3 - 2.0 * u2 + u;
		const double h01 = -2.0 * u3 + 3.0 * u2;
		const double h11 = u3 - u2;
		Vec3 out;

		for (std::size_t i = 0; i < 3; ++i)
		{
			const double y1 = from[i];
			const double y2 = to[i];
			const double s = (y2 - y1) / h;
			// Without a neighbour the end keeps the segment's own slope (the straight line).
			const double m1 = hasBefore ? KnotSlope((y1 - (*before)[i]) / h0, h0, s, h) : s;
			const double m2 = hasAfter ? KnotSlope(s, h, ((*after)[i] - y2) / h2, h2) : s;
			const double y = h00 * y1 + h10 * h * m1 + h01 * y2 + h11 * h * m2;
			out[i] = std::isfinite(y) ? static_cast<float>(y) : static_cast<float>(y1 + (y2 - y1) * u);
		}

		return out;
	}

	double RecordingRate(const EditHit& hit)
	{
		if (!hit.Clip)
		{
			return 1.0;
		}

		constexpr double Step = 1.0 / 480.0;
		const EditClip& clip = *hit.Clip;
		const double a = clip.Project.ToRecordingTime(clip.SourceAt(hit.Time - Step));
		const double b = clip.Project.ToRecordingTime(clip.SourceAt(hit.Time + Step));
		const double rate = std::abs(b - a) / (2.0 * Step);
		return std::isfinite(rate) ? rate : 1.0;
	}

	std::vector<ShutterSample> ShutterSamples(double frameTime, double frameRate, float shutterAngle, std::uint32_t count, double previous)
	{
		count = std::max(count, 1u);
		const double open = frameRate > 0.0 && shutterAngle > 0.0 ? double(shutterAngle) / 360.0 / frameRate : 0.0;
		const double slice = open / double(count);
		std::vector<ShutterSample> samples(count);
		double last = std::isfinite(previous) ? previous : frameTime - 0.5 * open - 0.5 * slice;

		for (std::uint32_t i = 0; i < count; ++i)
		{
			ShutterSample& s = samples[i];
			s.Time = frameTime - 0.5 * open + (double(i) + 0.5) * slice;
			const double span = s.Time - last;
			s.Exposure = span > 1.0e-9 ? static_cast<float>(std::min(slice / span, 64.0)) : 0.0f;
			last = s.Time;
		}

		return samples;
	}

} // namespace Swim::Replay
