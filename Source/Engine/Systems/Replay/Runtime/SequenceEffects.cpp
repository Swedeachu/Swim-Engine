#include "Engine/Systems/Replay/Runtime/SequenceEffects.h"

#include "Engine/Systems/Renderer/Runtime/ScreenGrade.h"

#include <algorithm>

namespace Engine
{

	void ApplySequenceEffects(const Swim::Replay::EffectState& e, RenderSettings& settings, std::shared_ptr<const ColorLut> lut)
	{
		auto& fx = settings.Effects;
		fx.MotionBlur = e.MotionBlur;
		fx.MotionBlurAngle = e.MotionBlurAngle;
		fx.ZoomBlur = e.ZoomBlur;
		fx.ZoomCenter = { e.ZoomCenter[0], e.ZoomCenter[1] };
		fx.ChromaticAberration = e.ChromaticAberration;
		fx.Exposure = e.Exposure;
		fx.Flash = e.Flash;
		fx.FlashColor = { e.FlashColor[0], e.FlashColor[1], e.FlashColor[2] };
		fx.Fade = e.Fade;
		fx.FadeColor = { e.FadeColor[0], e.FadeColor[1], e.FadeColor[2] };
		fx.Vignette = e.Vignette;
		fx.Letterbox = e.Letterbox;
		fx.LetterboxAspect = e.LetterboxAspect;
		settings.Blur.Strength = std::max(settings.Blur.Strength, e.Blur);

		const auto& g = e.Grade;
		auto& out = settings.Grade;
		out = {};
		out.Lift = g.Lift;
		out.LiftMaster = g.LiftMaster;
		out.Gamma = g.Gamma;
		out.GammaMaster = g.GammaMaster;
		out.Gain = g.Gain;
		out.GainMaster = g.GainMaster;
		out.Temperature = g.Temperature;
		out.Tint = g.Tint;
		out.Saturation = g.Saturation;
		out.Vibrance = g.Vibrance;
		out.Contrast = g.Contrast;
		out.Pivot = g.Pivot;
		out.ShadowTint = g.ShadowTint;
		out.MidTint = g.MidTint;
		out.HighlightTint = g.HighlightTint;
		out.Shoulder = g.Shoulder;
		out.Lut = g.LutBlend > 0.0f ? std::move(lut) : nullptr;
		out.LutBlend = out.Lut ? g.LutBlend : 0.0f;
		out.Grain = g.Grain;
		out.GrainSeed = g.GrainSeed;
		out.Sharpen = g.Sharpen;
		settings.Sanitize();
	}

	void ApplySequenceFx(const Swim::Replay::FxState& fx, RenderSettings& settings)
	{
		const auto place = [](const auto& from, auto& to)
		{
			if (from.World)
			{
				to.World = std::array<float, 3>{ (*from.World)[0], (*from.World)[1], (*from.World)[2] };
			}
			else
			{
				to.World.reset();
			}

			to.Screen = from.Screen ? *from.Screen : std::array<float, 2>{ 0.5f, 0.5f };
		};

		settings.Fx.Shockwaves.clear();
		settings.Fx.Sparks.clear();

		for (const auto& w : fx.Shockwaves)
		{
			RenderSettings::ScreenShockwave out;
			place(w, out);
			out.Radius = w.Radius;
			out.Thickness = w.Thickness;
			out.Strength = w.Strength;
			settings.Fx.Shockwaves.push_back(out);
		}

		for (const auto& p : fx.Sparks)
		{
			RenderSettings::ScreenSparkBurst out;
			place(p, out);
			out.Age = p.Age;
			out.Lifetime = p.Lifetime;
			out.Count = p.Count;
			out.Speed = p.Speed;
			out.Gravity = p.Gravity;
			out.Direction = p.Direction;
			out.Spread = p.Spread;
			out.Width = p.Width;
			out.ColorStart = p.ColorStart;
			out.ColorEnd = p.ColorEnd;
			out.Strength = p.Strength;
			out.Seed = p.Seed;
			settings.Fx.Sparks.push_back(out);
		}

		auto& e = settings.Effects;

		if (fx.Flash > 0.0f)
		{
			if (fx.Flash > e.Flash)
			{
				e.FlashColor = fx.FlashColor;
			}

			e.Flash = std::min(1.0f, e.Flash + fx.Flash);
		}

		e.ChromaticAberration = std::min(0.1f, e.ChromaticAberration + fx.Chromatic);
		settings.Sanitize();
	}

	SequenceLut::SequenceLut(std::function<std::filesystem::path(const std::string&)> r) : resolve(std::move(r))
	{
	}

	std::shared_ptr<const ColorLut> SequenceLut::Get(const std::string& path)
	{
		if (path != loadedPath)
		{
			loadedPath = path;
			lut.reset();
			error.clear();

			if (!path.empty())
			{
				lut = LoadCubeLut(resolve ? resolve(path) : std::filesystem::path(path), &error);
			}
		}

		return lut;
	}

} // namespace Engine
