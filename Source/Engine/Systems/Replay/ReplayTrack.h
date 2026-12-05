#pragma once

#include "Engine/Systems/Replay/ReplayTypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Swim::Replay
{

	// How a key moves to the next one.
	enum class Ease : std::uint8_t
	{
		Step,	// Hold until the next key.
		Linear, // Constant speed.
		Smooth, // Ease in and out (smoothstep).
		In,		// Accelerate.
		Out,	// Decelerate.
		Spline, // Catmull-Rom through the neighbouring keys (smooth camera paths).
		Bezier, // A cubic Bezier shaped by this key's OutHandle and the next key's InHandle.
		// The standard families, each in (accelerate), out (decelerate) and in_out. Back
		// overshoots by the key's Overshoot (the others stay within 0..1 and never turn back).
		SineIn,
		SineOut,
		SineInOut,
		QuadIn,
		QuadOut,
		QuadInOut,
		CubicIn,
		CubicOut,
		CubicInOut,
		QuartIn,
		QuartOut,
		QuartInOut,
		QuintIn,
		QuintOut,
		QuintInOut,
		ExpoIn,
		ExpoOut,
		ExpoInOut,
		CircIn,
		CircOut,
		CircInOut,
		BackIn,
		BackOut,
		BackInOut,
	};

	// The usual back overshoot (about 10%).
	inline constexpr float DefaultOvershoot = 1.70158f;

	// An ease with its back overshoot, as a key stores them (converts from and to Ease).
	struct EaseSpec
	{
		EaseSpec(Ease ease = Ease::Linear, float overshoot = DefaultOvershoot) : Kind(ease), Overshoot(overshoot) {}

		operator Ease() const { return Kind; }

		Ease Kind;
		float Overshoot;
	};

	// Names: step, linear, smooth, in, out, spline, bezier, and <family>_in, <family>_out,
	// <family>_in_out for sine, quad, cubic, quart, quint, expo, circ and back.
	const char* ToString(Ease ease);

	bool ParseEase(std::string_view text, Ease& ease);

	// Every ease name, in enum order.
	const std::vector<std::string_view>& EaseNames();

	bool IsBackEase(Ease ease);

	float ApplyEase(Ease ease, float t, float overshoot = DefaultOvershoot);

	// The Bezier ease of one segment, in segment-normalized (time fraction, value fraction)
	// space: P0 = (0, 0), P1 = out, P2 = (1, 1) + in, P3 = (1, 1). Handle x is clamped into
	// [0, 1] so time stays monotonic; y is free (overshoot is allowed). Returns the value
	// fraction at time fraction t (clamped to [0, 1]).
	float BezierEase(const std::array<float, 2>& out, const std::array<float, 2>& in, float t);

	namespace TrackMath
	{

		inline float Lerp(float a, float b, float t)
		{
			return a + (b - a) * t;
		}

		template <std::size_t N> std::array<float, N> Lerp(const std::array<float, N>& a, const std::array<float, N>& b, float t)
		{
			std::array<float, N> out;

			for (std::size_t i = 0; i < N; ++i)
			{
				out[i] = a[i] + (b[i] - a[i]) * t;
			}

			return out;
		}

		inline float CatmullRom(float p0, float p1, float p2, float p3, float t)
		{
			const float t2 = t * t;
			const float t3 = t2 * t;
			return 0.5f *
				(2.0f * p1 + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 + (3.0f * p1 - p0 - 3.0f * p2 + p3) * t3);
		}

		template <std::size_t N>
		std::array<float, N> CatmullRom(const std::array<float, N>& p0, const std::array<float, N>& p1, const std::array<float, N>& p2,
			const std::array<float, N>& p3, float t)
		{
			std::array<float, N> out;

			for (std::size_t i = 0; i < N; ++i)
			{
				out[i] = CatmullRom(p0[i], p1[i], p2[i], p3[i], t);
			}

			return out;
		}

		// Per value type: how keys blend. Rotations slerp (a spline eases the parameter).
		template <typename T> struct Interp
		{
			static T Blend(const T& a, const T& b, float t) { return Lerp(a, b, t); }

			static T Spline(const T& p0, const T& p1, const T& p2, const T& p3, float t) { return CatmullRom(p0, p1, p2, p3, t); }
		};

		template <> struct Interp<Quat>
		{
			static Quat Blend(const Quat& a, const Quat& b, float t) { return Animation::Slerp(a, b, t); }

			static Quat Spline(const Quat&, const Quat& p1, const Quat& p2, const Quat&, float t)
			{
				return Animation::Slerp(p1, p2, t * t * (3.0f - 2.0f * t));
			}
		};

		template <> struct Interp<bool>
		{
			static bool Blend(bool a, bool b, float t) { return t >= 1.0f ? b : a; }

			static bool Spline(bool, bool p1, bool p2, bool, float t) { return t >= 1.0f ? p2 : p1; }
		};

		template <> struct Interp<Value>
		{
			static Value Blend(const Value& a, const Value& b, float t) { return Replay::Blend(a, b, t); }

			static Value Spline(const Value&, const Value& p1, const Value& p2, const Value&, float t) { return Replay::Blend(p1, p2, t); }
		};

	} // namespace TrackMath

	template <typename T> struct TrackKey
	{
		double Time = 0.0;
		T Data{};
		Ease Interp = Ease::Linear;
		// Bezier handles (Ease::Bezier), relative to their key: x = time as a fraction of the
		// segment's duration, y = value as a fraction of the segment's value change. This
		// key's OutHandle and the next key's InHandle shape the segment between them. The
		// defaults give flat tangents (ease in and out); (1/3, 1/3) and (-1/3, -1/3) is linear.
		std::array<float, 2> OutHandle{ 1.0f / 3.0f, 0.0f };
		std::array<float, 2> InHandle{ -1.0f / 3.0f, 0.0f };
		float Overshoot = DefaultOvershoot; // Back eases only.
		// Spatial tangents (Vec3 tracks only; ignored for other types), as offsets from Data.
		// This key's SpatialOut and the next key's SpatialIn make the path between them a cubic
		// Bezier. With neither set the segment keeps its usual straight or spline shape.
		std::optional<Vec3> SpatialIn;
		std::optional<Vec3> SpatialOut;
		// A beat anchor: the timeline time this key should land on. RetimeToAnchors fits the
		// time scale so the content keyed here plays at that time, and moves the key there.
		std::optional<double> Anchor;

		bool HasDefaultHandles() const
		{
			return OutHandle[0] == 1.0f / 3.0f && OutHandle[1] == 0.0f && InHandle[0] == -1.0f / 3.0f && InHandle[1] == 0.0f;
		}
	};

	// The eased fraction (0 at a, 1 at b) of the segment a -> b at time fraction t, exactly as
	// Track::Evaluate blends it, for drawing curves. Spline segments (which depend on the
	// neighbouring keys) report t.
	template <typename T> float EvaluateSegmentFraction(const TrackKey<T>& a, const TrackKey<T>& b, float t)
	{
		if (a.Interp == Ease::Bezier)
		{
			return BezierEase(a.OutHandle, b.InHandle, t);
		}

		return a.Interp == Ease::Spline ? std::clamp(t, 0.0f, 1.0f) : ApplyEase(a.Interp, t, a.Overshoot);
	}

	// Whether the segment a -> b follows a spatial Bezier path (Vec3 tracks).
	template <typename T> bool HasSpatialPath(const TrackKey<T>& a, const TrackKey<T>& b)
	{
		return a.SpatialOut.has_value() || b.SpatialIn.has_value();
	}

	// The point at fraction (0 at a, 1 at b) of the spatial path a -> b: the cubic Bezier
	// a, a + a.SpatialOut, b + b.SpatialIn, b, travelled at constant speed so the segment's
	// temporal ease alone sets the timing. Fractions outside 0..1 (back eases) extrapolate
	// the curve.
	inline Vec3 SpatialPathPoint(const TrackKey<Vec3>& a, const TrackKey<Vec3>& b, float fraction)
	{
		Vec3 c1 = a.Data;
		Vec3 c2 = b.Data;

		for (std::size_t i = 0; i < 3; ++i)
		{
			c1[i] += a.SpatialOut ? (*a.SpatialOut)[i] : 0.0f;
			c2[i] += b.SpatialIn ? (*b.SpatialIn)[i] : 0.0f;
		}

		const auto curve = [&](float u)
		{
			const float v = 1.0f - u;
			const float w0 = v * v * v;
			const float w1 = 3.0f * v * v * u;
			const float w2 = 3.0f * v * u * u;
			const float w3 = u * u * u;
			Vec3 p;

			for (std::size_t i = 0; i < 3; ++i)
			{
				p[i] = w0 * a.Data[i] + w1 * c1[i] + w2 * c2[i] + w3 * b.Data[i];
			}

			return p;
		};

		if (!(fraction > 0.0f && fraction < 1.0f))
		{
			return std::isfinite(fraction) ? curve(fraction) : a.Data;
		}

		constexpr std::size_t Samples = 24;
		std::array<float, Samples + 1> length{};
		Vec3 previous = a.Data;

		for (std::size_t s = 1; s <= Samples; ++s)
		{
			const Vec3 p = curve(static_cast<float>(s) / Samples);
			const float dx = p[0] - previous[0];
			const float dy = p[1] - previous[1];
			const float dz = p[2] - previous[2];
			length[s] = length[s - 1] + std::sqrt(dx * dx + dy * dy + dz * dz);
			previous = p;
		}

		if (length[Samples] <= 0.0f)
		{
			return a.Data;
		}

		const float target = fraction * length[Samples];
		const std::size_t s = std::clamp<std::size_t>(
			static_cast<std::size_t>(std::upper_bound(length.begin(), length.end(), target) - length.begin()), 1, Samples);
		const float piece = length[s] - length[s - 1];
		const float local = piece > 0.0f ? (target - length[s - 1]) / piece : 0.0f;
		return curve((static_cast<float>(s - 1) + local) / Samples);
	}

	// Keyframed values over time. Before the first key the first value holds, after the
	// last key the last value holds; an empty track has no value (no override).
	template <typename T> class Track
	{

	  public:
		std::vector<TrackKey<T>> Keys; // Sorted by time.

		bool Empty() const { return Keys.empty(); }

		// Adds a key or replaces the one at (nearly) the same time. Returns its index.
		// A non-finite time is ignored (returns Keys.size()).
		std::size_t Set(double time, T value, EaseSpec ease = Ease::Linear)
		{
			if (!std::isfinite(time))
			{
				return Keys.size();
			}

			const auto at = std::lower_bound(Keys.begin(), Keys.end(), time - Epsilon,
				[](const TrackKey<T>& k, double t)
				{
					return k.Time < t;
				});

			if (at != Keys.end() && std::abs(at->Time - time) <= Epsilon)
			{
				at->Data = std::move(value);
				at->Interp = ease.Kind;
				at->Overshoot = ease.Overshoot;
				return static_cast<std::size_t>(at - Keys.begin());
			}

			TrackKey<T> key{ time, std::move(value), ease.Kind };
			key.Overshoot = ease.Overshoot;
			return static_cast<std::size_t>(Keys.insert(at, std::move(key)) - Keys.begin());
		}

		// Sets (or with nullopt clears) the beat anchor of the key nearest to time within
		// tolerance. False when there is no such key.
		bool SetAnchor(double time, std::optional<double> anchor, double tolerance = Epsilon)
		{
			TrackKey<T>* best = nullptr;
			double bestDistance = tolerance;

			for (auto& key : Keys)
			{
				const double distance = std::abs(key.Time - time);

				if (distance <= bestDistance)
				{
					best = &key;
					bestDistance = distance;
				}
			}

			if (!best || (anchor && !std::isfinite(*anchor)))
			{
				return false;
			}

			best->Anchor = anchor;
			return true;
		}

		// Removes the key nearest to time within tolerance.
		bool Remove(double time, double tolerance = Epsilon)
		{
			auto best = Keys.end();
			double bestDistance = tolerance;

			for (auto it = Keys.begin(); it != Keys.end(); ++it)
			{
				const double distance = std::abs(it->Time - time);

				if (distance <= bestDistance)
				{
					best = it;
					bestDistance = distance;
				}
			}

			if (best == Keys.end())
			{
				return false;
			}

			Keys.erase(best);
			return true;
		}

		std::optional<T> Evaluate(double time) const
		{
			if (Keys.empty())
			{
				return std::nullopt;
			}

			if (time <= Keys.front().Time)
			{
				return Keys.front().Data;
			}

			if (time >= Keys.back().Time)
			{
				return Keys.back().Data;
			}

			const auto next = std::upper_bound(Keys.begin(), Keys.end(), time,
				[](double t, const TrackKey<T>& k)
				{
					return t < k.Time;
				});
			const std::size_t i = static_cast<std::size_t>(next - Keys.begin()) - 1;
			const TrackKey<T>& a = Keys[i];
			const TrackKey<T>& b = Keys[i + 1];
			const double span = b.Time - a.Time;
			const float t = span > 0.0 ? static_cast<float>((time - a.Time) / span) : 1.0f;

			if (a.Interp == Ease::Step)
			{
				return a.Data;
			}

			if constexpr (std::is_same_v<T, Vec3>)
			{
				if (HasSpatialPath(a, b))
				{
					return SpatialPathPoint(a, b, EvaluateSegmentFraction(a, b, t));
				}
			}

			if (a.Interp == Ease::Spline)
			{
				const T& p0 = i > 0 ? Keys[i - 1].Data : a.Data;
				const T& p3 = i + 2 < Keys.size() ? Keys[i + 2].Data : b.Data;
				return TrackMath::Interp<T>::Spline(p0, a.Data, b.Data, p3, t);
			}

			return TrackMath::Interp<T>::Blend(a.Data, b.Data, EvaluateSegmentFraction(a, b, t));
		}

		static constexpr double Epsilon = 1.0e-6;
	};

	// Points along a Vec3 track's path for drawing it: perSegment points per segment (evenly
	// spaced along spatial paths, even in time otherwise) plus the last key. A step segment
	// adds only its first key.
	inline std::vector<Vec3> SamplePath(const Track<Vec3>& track, std::size_t perSegment = 16)
	{
		std::vector<Vec3> points;

		if (track.Keys.empty())
		{
			return points;
		}

		perSegment = std::max<std::size_t>(perSegment, 1);

		for (std::size_t k = 0; k + 1 < track.Keys.size(); ++k)
		{
			const TrackKey<Vec3>& a = track.Keys[k];
			const TrackKey<Vec3>& b = track.Keys[k + 1];
			const std::size_t count = a.Interp == Ease::Step ? 1 : perSegment;

			for (std::size_t s = 0; s < count; ++s)
			{
				const float f = static_cast<float>(s) / static_cast<float>(perSegment);

				if (a.Interp != Ease::Step && HasSpatialPath(a, b))
				{
					points.push_back(SpatialPathPoint(a, b, f));
				}
				else
				{
					points.push_back(track.Evaluate(a.Time + (b.Time - a.Time) * f).value_or(a.Data));
				}
			}
		}

		points.push_back(track.Keys.back().Data);
		return points;
	}

	struct SpatialTangents
	{
		Vec3 In{};
		Vec3 Out{};
	};

	// Smooth starting tangents for key index (Catmull-Rom through its neighbours), for an
	// editor to fill in when the user first pulls out a key's handles. Zero at an index
	// outside the track.
	inline SpatialTangents AutoSpatialTangents(const Track<Vec3>& track, std::size_t index)
	{
		SpatialTangents tangents;

		if (index >= track.Keys.size())
		{
			return tangents;
		}

		const Vec3& previous = track.Keys[index > 0 ? index - 1 : index].Data;
		const Vec3& next = track.Keys[index + 1 < track.Keys.size() ? index + 1 : index].Data;

		for (std::size_t i = 0; i < 3; ++i)
		{
			const float third = (next[i] - previous[i]) / 6.0f;
			tangents.Out[i] = third;
			tangents.In[i] = -third;
		}

		return tangents;
	}

} // namespace Swim::Replay
