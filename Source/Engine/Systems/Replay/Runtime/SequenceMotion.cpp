#include "Engine/Systems/Replay/Runtime/SequenceMotion.h"

#include <algorithm>
#include <cmath>

namespace Engine
{

	float MotionBlurExposure(const Swim::Replay::VelocityBlurState& blur, const MotionBlurTiming& timing)
	{
		const double rate = std::isfinite(timing.FrameRate) && timing.FrameRate > 0.0 ? timing.FrameRate : 60.0;
		const double frame = 1.0 / rate;
		const double open = timing.Slice > 0.0 ? timing.Slice : std::max(double(blur.ShutterAngle), 0.0) / 360.0 * frame;
		const double span = std::isfinite(timing.Span) && timing.Span > 1.0e-9 ? timing.Span : frame;
		double exposure = open / span;

		if (blur.SpeedOverride > 0.0f)
		{
			exposure *= double(blur.SpeedOverride) / std::max(std::abs(timing.Speed), 0.01);
		}

		return std::isfinite(exposure) ? static_cast<float>(std::clamp(exposure, 0.0, 64.0)) : 0.0f;
	}

	void ApplyMotionBlur(const Swim::Replay::VelocityBlurState& blur, const MotionBlurTiming& timing, RenderSettings& settings)
	{
		auto& out = settings.MotionBlur;
		out.Enabled = blur.Amount > 0.0f;
		out.Mode = blur.CameraOnly ? Swim::Render::MotionBlurMode::Camera : Swim::Render::MotionBlurMode::Object;
		out.Exposure = MotionBlurExposure(blur, timing);
		out.Strength = blur.Amount;
		out.MaxBlur = blur.MaxBlur;
		out.Samples = static_cast<std::uint32_t>(std::lround(std::clamp(blur.Samples, 4.0f, 32.0f)));
		settings.Sanitize();
	}

} // namespace Engine
