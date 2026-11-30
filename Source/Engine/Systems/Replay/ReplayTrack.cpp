#include "Engine/Systems/Replay/ReplayTrack.h"

#include <algorithm>
#include <cmath>

namespace Swim::Replay
{

	namespace
	{

		constexpr float HalfPi = 1.57079632679f;

		// The in curve of a family (0 -> 1, accelerating); out and in_out are built from it.
		float EaseInCurve(int family, float t, float overshoot)
		{
			switch (family)
			{
			case 0: // Sine.
				return 1.0f - std::cos(t * HalfPi);
			case 1:
				return t * t;
			case 2:
				return t * t * t;
			case 3:
				return t * t * t * t;
			case 4:
				return t * t * t * t * t;
			case 5:												// Expo.
				return (std::exp2(10.0f * t) - 1.0f) / 1023.0f; // Rescaled to start at exactly 0.
			case 6:												// Circ.
				return 1.0f - std::sqrt(std::max(0.0f, 1.0f - t * t));
			default: // Back.
				return t * t * ((overshoot + 1.0f) * t - overshoot);
			}
		}

	} // namespace

	const std::vector<std::string_view>& EaseNames()
	{
		static const std::vector<std::string_view> names{ "step", "linear", "smooth", "in", "out", "spline", "bezier", "sine_in",
			"sine_out", "sine_in_out", "quad_in", "quad_out", "quad_in_out", "cubic_in", "cubic_out", "cubic_in_out", "quart_in",
			"quart_out", "quart_in_out", "quint_in", "quint_out", "quint_in_out", "expo_in", "expo_out", "expo_in_out", "circ_in",
			"circ_out", "circ_in_out", "back_in", "back_out", "back_in_out" };
		return names;
	}

	const char* ToString(Ease ease)
	{
		const auto& names = EaseNames();
		const std::size_t i = static_cast<std::size_t>(ease);
		return i < names.size() ? names[i].data() : "linear";
	}

	bool ParseEase(std::string_view text, Ease& ease)
	{
		const auto& names = EaseNames();

		for (std::size_t i = 0; i < names.size(); ++i)
		{
			if (text == names[i])
			{
				ease = static_cast<Ease>(i);
				return true;
			}
		}

		return false;
	}

	bool IsBackEase(Ease ease)
	{
		return ease == Ease::BackIn || ease == Ease::BackOut || ease == Ease::BackInOut;
	}

	float ApplyEase(Ease ease, float t, float overshoot)
	{
		t = std::clamp(t, 0.0f, 1.0f);

		if (ease >= Ease::SineIn && ease <= Ease::BackInOut)
		{
			const int index = static_cast<int>(ease) - static_cast<int>(Ease::SineIn);
			const int family = index / 3;
			overshoot = std::isfinite(overshoot) ? std::clamp(overshoot, 0.0f, 10.0f) : DefaultOvershoot;

			switch (index % 3)
			{
			case 0:
				return EaseInCurve(family, t, overshoot);
			case 1:
				return 1.0f - EaseInCurve(family, 1.0f - t, overshoot);
			default:
				// Back in_out uses the customary 1.525x overshoot on each half.
				return t < 0.5f ? 0.5f * EaseInCurve(family, 2.0f * t, family == 7 ? overshoot * 1.525f : overshoot)
								: 1.0f - 0.5f * EaseInCurve(family, 2.0f - 2.0f * t, family == 7 ? overshoot * 1.525f : overshoot);
			}
		}

		switch (ease)
		{
		case Ease::Step:
			return t >= 1.0f ? 1.0f : 0.0f;
		case Ease::Smooth:
			return t * t * (3.0f - 2.0f * t);
		case Ease::In:
			return t * t;
		case Ease::Out:
			return 1.0f - (1.0f - t) * (1.0f - t);
		case Ease::Bezier:
			return BezierEase({ 1.0f / 3.0f, 0.0f }, { -1.0f / 3.0f, 0.0f }, t);
		default:
			return t;
		}
	}

	float BezierEase(const std::array<float, 2>& out, const std::array<float, 2>& in, float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		const float x1 = std::isfinite(out[0]) ? std::clamp(out[0], 0.0f, 1.0f) : 1.0f / 3.0f;
		const float x2 = std::isfinite(in[0]) ? std::clamp(1.0f + in[0], 0.0f, 1.0f) : 2.0f / 3.0f;
		const float y1 = std::isfinite(out[1]) ? out[1] : 0.0f;
		const float y2 = std::isfinite(in[1]) ? 1.0f + in[1] : 1.0f;
		const auto cubic = [](float p1, float p2, float s)
		{
			const float u = 1.0f - s;
			return 3.0f * u * u * s * p1 + 3.0f * u * s * s * p2 + s * s * s;
		};

		// x(s) is non-decreasing with both x controls in [0, 1]: bisect for x(s) = t.
		float low = 0.0f;
		float high = 1.0f;

		for (int i = 0; i < 30; ++i)
		{
			const float mid = 0.5f * (low + high);
			(cubic(x1, x2, mid) < t ? low : high) = mid;
		}

		return cubic(y1, y2, 0.5f * (low + high));
	}

} // namespace Swim::Replay
