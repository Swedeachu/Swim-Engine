#include "Engine/Systems/Replay/ReplaySequence.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	const char* ToString(TransitionKind kind)
	{
		switch (kind)
		{
		case TransitionKind::Crossfade:
			return "crossfade";
		case TransitionKind::Fade:
			return "fade";
		case TransitionKind::WhipPan:
			return "whip_pan";
		case TransitionKind::ZoomBlur:
			return "zoom_blur";
		case TransitionKind::Flash:
			return "flash";
		default:
			return "cut";
		}
	}

	const char* ToString(TransitionAlign align)
	{
		switch (align)
		{
		case TransitionAlign::Start:
			return "start";
		case TransitionAlign::End:
			return "end";
		default:
			return "center";
		}
	}

	bool ParseTransitionAlign(std::string_view text, TransitionAlign& align)
	{
		for (const TransitionAlign a : { TransitionAlign::Center, TransitionAlign::Start, TransitionAlign::End })
		{
			if (text == ToString(a))
			{
				align = a;
				return true;
			}
		}

		return false;
	}

	bool ParseTransitionKind(std::string_view text, TransitionKind& kind)
	{
		if (text == "dip")
		{
			kind = TransitionKind::Fade;
			return true;
		}

		for (const TransitionKind k : { TransitionKind::Cut, TransitionKind::Crossfade, TransitionKind::Fade, TransitionKind::WhipPan,
				 TransitionKind::ZoomBlur, TransitionKind::Flash })
		{
			if (text == ToString(k))
			{
				kind = k;
				return true;
			}
		}

		return false;
	}

	namespace
	{

		double Finite(double value, double fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		// The fade half-length of an item's Enter transition (limited to half of each side).
		double FadeHalf(const SequenceItem& item, std::span<const SequenceSpan> spans, std::size_t index)
		{
			if (item.Enter.Kind != TransitionKind::Fade || !(item.Enter.Duration > 0.0))
			{
				return 0.0;
			}

			double half = item.Enter.Duration * 0.5;
			half = std::min(half, spans[index].End - spans[index].Start);

			if (index > 0)
			{
				half = std::min(half, spans[index - 1].End - spans[index - 1].Start);
			}

			return std::max(half, 0.0);
		}

		float Smoothstep(double x)
		{
			const double t = std::clamp(x, 0.0, 1.0);
			return static_cast<float>(t * t * (3.0 - 2.0 * t));
		}

		bool IsEffectTransition(TransitionKind kind)
		{
			return kind == TransitionKind::WhipPan || kind == TransitionKind::ZoomBlur || kind == TransitionKind::Flash;
		}

		float Saturate(float value)
		{
			return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
		}

		float FiniteF(float value, float fallback = 0.0f)
		{
			return std::isfinite(value) ? value : fallback;
		}

		Json AudioClipJson(const AudioClip& clip)
		{
			Json j = Json::MakeObject();
			j["name"] = clip.Name;
			j["path"] = clip.Path;
			j["start"] = clip.Start;
			j["fileOffset"] = clip.FileOffset;

			if (clip.Length >= 0.0)
			{
				j["length"] = clip.Length;
			}

			j["gain"] = clip.Gain;
			j["fadeIn"] = clip.FadeIn;
			j["fadeOut"] = clip.FadeOut;

			if (clip.Muted)
			{
				j["muted"] = true;
			}

			if (clip.Pan != 0.0f)
			{
				j["pan"] = clip.Pan;
			}

			return j;
		}

		AudioClip AudioClipFromJson(const Json& j)
		{
			AudioClip clip;
			clip.Name = j["name"].AsString();
			clip.Path = j["path"].AsString();

			if (clip.Path.empty())
			{
				throw std::runtime_error("an audio clip has no path");
			}

			clip.Start = Finite(j["start"].AsNumber(0.0), 0.0);
			clip.FileOffset = std::max(Finite(j["fileOffset"].AsNumber(0.0), 0.0), 0.0);
			clip.Length = Finite(j["length"].AsNumber(-1.0), -1.0);
			clip.Gain = std::max(FiniteF(j["gain"].AsFloat(1.0f), 1.0f), 0.0f);
			clip.FadeIn = std::max(Finite(j["fadeIn"].AsNumber(0.0), 0.0), 0.0);
			clip.FadeOut = std::max(Finite(j["fadeOut"].AsNumber(0.0), 0.0), 0.0);
			clip.Muted = j["muted"].AsBool(false);
			clip.Pan = std::clamp(FiniteF(j["pan"].AsFloat(0.0f), 0.0f), -1.0f, 1.0f);
			return clip;
		}

	} // namespace

	// ---- Effects ---------------------------------------------------------------------------

	const std::vector<std::string>& EffectTracks::FloatChannels()
	{
		static const std::vector<std::string> names{ "blur", "motion_blur", "motion_angle", "zoom_blur", "zoom_x", "zoom_y", "exposure",
			"flash", "fade", "vignette", "letterbox", "letterbox_aspect", "chromatic", "lift_master", "gamma_master", "gain_master",
			"temperature", "tint", "saturation", "vibrance", "contrast", "pivot", "shoulder", "lut_blend", "grain", "sharpen" };
		return names;
	}

	const std::vector<std::string>& EffectTracks::ColorChannels()
	{
		static const std::vector<std::string> names{ "flash_color", "fade_color", "lift", "gamma", "gain", "shadow_tint", "mid_tint",
			"highlight_tint" };
		return names;
	}

	const std::vector<std::string>& EffectTracks::GradeChannels()
	{
		static const std::vector<std::string> names{ "lift", "lift_master", "gamma", "gamma_master", "gain", "gain_master", "temperature",
			"tint", "saturation", "vibrance", "contrast", "pivot", "shadow_tint", "mid_tint", "highlight_tint", "shoulder", "lut_blend",
			"grain", "sharpen" };
		return names;
	}

	bool GradeState::IsNeutral() const
	{
		const Vec3 zero{ 0.0f, 0.0f, 0.0f };
		const Vec3 one{ 1.0f, 1.0f, 1.0f };
		return Lift == zero && LiftMaster == 0.0f && Gamma == one && GammaMaster == 1.0f && Gain == one && GainMaster == 1.0f &&
			Temperature == 0.0f && Tint == 0.0f && Saturation == 1.0f && Vibrance == 0.0f && Contrast == 1.0f && ShadowTint == zero &&
			MidTint == zero && HighlightTint == zero && Shoulder == 0.0f && LutBlend == 0.0f && Grain == 0.0f && Sharpen == 0.0f;
	}

	bool EffectTracks::IsFloatChannel(std::string_view name)
	{
		const auto& names = FloatChannels();
		return std::find(names.begin(), names.end(), name) != names.end();
	}

	bool EffectTracks::IsColorChannel(std::string_view name)
	{
		const auto& names = ColorChannels();
		return std::find(names.begin(), names.end(), name) != names.end();
	}

	EffectState EffectTracks::Evaluate(double time) const
	{
		EffectState e;
		const auto value = [&](const char* name, float fallback)
		{
			const auto found = Floats.find(name);
			return found == Floats.end() ? fallback : FiniteF(found->second.Evaluate(time).value_or(fallback), fallback);
		};
		const auto color = [&](const char* name, const Vec3& fallback)
		{
			const auto found = Colors.find(name);
			return found == Colors.end() ? fallback : found->second.Evaluate(time).value_or(fallback);
		};
		e.Blur = Saturate(value("blur", 0.0f));
		e.MotionBlur = std::max(value("motion_blur", 0.0f), 0.0f);
		e.MotionBlurAngle = value("motion_angle", 0.0f);
		e.ZoomBlur = Saturate(value("zoom_blur", 0.0f));
		e.ZoomCenter = { value("zoom_x", 0.5f), value("zoom_y", 0.5f) };
		e.Exposure = std::clamp(value("exposure", 0.0f), -16.0f, 16.0f);
		e.Flash = Saturate(value("flash", 0.0f));
		e.FlashColor = color("flash_color", e.FlashColor);
		e.Fade = Saturate(value("fade", 0.0f));
		e.FadeColor = color("fade_color", e.FadeColor);
		e.Vignette = Saturate(value("vignette", 0.0f));
		e.Letterbox = Saturate(value("letterbox", 0.0f));
		e.LetterboxAspect = std::clamp(value("letterbox_aspect", 2.39f), 0.1f, 10.0f);
		e.ChromaticAberration = std::clamp(value("chromatic", 0.0f), 0.0f, 0.1f);
		GradeState& g = e.Grade;
		g.Lift = color("lift", g.Lift);
		g.LiftMaster = value("lift_master", 0.0f);
		g.Gamma = color("gamma", g.Gamma);
		g.GammaMaster = value("gamma_master", 1.0f);
		g.Gain = color("gain", g.Gain);
		g.GainMaster = value("gain_master", 1.0f);
		g.Temperature = std::clamp(value("temperature", 0.0f), -100.0f, 100.0f);
		g.Tint = std::clamp(value("tint", 0.0f), -100.0f, 100.0f);
		g.Saturation = std::clamp(value("saturation", 1.0f), 0.0f, 4.0f);
		g.Vibrance = std::clamp(value("vibrance", 0.0f), -1.0f, 1.0f);
		g.Contrast = std::clamp(value("contrast", 1.0f), 0.05f, 4.0f);
		g.Pivot = std::clamp(value("pivot", 0.18f), 0.01f, 1.0f);
		g.ShadowTint = color("shadow_tint", g.ShadowTint);
		g.MidTint = color("mid_tint", g.MidTint);
		g.HighlightTint = color("highlight_tint", g.HighlightTint);
		g.Shoulder = Saturate(value("shoulder", 0.0f));
		g.LutBlend = Saturate(value("lut_blend", 0.0f));
		g.Grain = Saturate(value("grain", 0.0f));
		g.Sharpen = Saturate(value("sharpen", 0.0f));
		g.GrainSeed =
			std::isfinite(time) ? static_cast<std::uint32_t>(static_cast<std::int64_t>(std::floor(time * 24.0)) & 0xFFFFFFFF) : 0u;
		return e;
	}

	EffectState TransitionEffects(const std::vector<SequenceItem>& items, std::span<const SequenceSpan> spans, double time)
	{
		EffectState e;
		const std::size_t n = std::min(items.size(), spans.size());
		time = Finite(time, 0.0);

		for (std::size_t i = 1; i < n; ++i)
		{
			const Transition& t = items[i].Enter;

			if (!IsEffectTransition(t.Kind) || !(t.Duration > 0.0))
			{
				continue;
			}

			const double cut = spans[i].Start;
			const double half =
				std::min({ t.Duration * 0.5, (spans[i].End - spans[i].Start) * 0.5, (spans[i - 1].End - spans[i - 1].Start) * 0.5 });

			if (!(half > 0.0) || std::abs(time - cut) >= half)
			{
				continue;
			}

			const double u = (time - cut) / half; // -1 .. 1, 0 on the cut.
			const float peak = Smoothstep(1.0 - std::abs(u));

			switch (t.Kind)
			{
			case TransitionKind::WhipPan:
			{
				const float amount = (t.Strength > 0.0f ? t.Strength : 160.0f) * peak;

				if (amount > e.MotionBlur)
				{
					e.MotionBlur = amount;
					e.MotionBlurAngle = t.Angle;
				}

				break;
			}
			case TransitionKind::ZoomBlur:
				e.ZoomBlur = std::max(e.ZoomBlur, Saturate((t.Strength > 0.0f ? t.Strength : 0.4f) * peak));
				break;
			default:
			{
				// A quick rise into the cut, then a longer decay.
				const double x = u < 0.0 ? 1.0 + u : 1.0 - u;
				const float shape = static_cast<float>(u < 0.0 ? x * x * x * x : x * x);
				const float amount = Saturate((t.Strength > 0.0f ? t.Strength : 1.0f) * shape);

				if (amount > e.Flash)
				{
					e.Flash = amount;
					const bool black = t.Color[0] <= 0.0f && t.Color[1] <= 0.0f && t.Color[2] <= 0.0f;
					e.FlashColor = black ? Vec3{ 1.0f, 1.0f, 1.0f } : t.Color;
				}

				break;
			}
			}
		}

		return e;
	}

	EffectState CombineEffects(const EffectState& a, const EffectState& b)
	{
		EffectState e = a;
		e.Blur = Saturate(a.Blur + b.Blur);
		e.MotionBlur = a.MotionBlur + b.MotionBlur;
		e.MotionBlurAngle = b.MotionBlur > a.MotionBlur ? b.MotionBlurAngle : a.MotionBlurAngle;
		e.ZoomBlur = Saturate(a.ZoomBlur + b.ZoomBlur);
		e.Exposure = a.Exposure + b.Exposure;
		e.Flash = Saturate(a.Flash + b.Flash);
		e.FlashColor = b.Flash > a.Flash ? b.FlashColor : a.FlashColor;
		e.Fade = Saturate(a.Fade + b.Fade);
		e.FadeColor = b.Fade > a.Fade ? b.FadeColor : a.FadeColor;
		e.Vignette = Saturate(a.Vignette + b.Vignette);
		e.Letterbox = Saturate(a.Letterbox + b.Letterbox);
		e.ChromaticAberration = std::clamp(a.ChromaticAberration + b.ChromaticAberration, 0.0f, 0.1f);

		if (b.Glow > a.Glow)
		{
			e.GlowRadius = b.GlowRadius;
			e.GlowThreshold = b.GlowThreshold;
		}

		e.Glow = Saturate(a.Glow + b.Glow);

		if (b.Flare > a.Flare)
		{
			e.FlareCenter = b.FlareCenter;
			e.FlareSize = b.FlareSize;
			e.FlareStreak = b.FlareStreak;
			e.FlareColor = b.FlareColor;
		}

		e.Flare = std::max(a.Flare, b.Flare);
		e.VelocityBlur = b.VelocityBlur.Amount > a.VelocityBlur.Amount ? b.VelocityBlur : a.VelocityBlur;
		e.Look = CombineLooks(a.Look, b.Look);
		return e;
	}

	// ---- Audio clips -----------------------------------------------------------------------

	double AudioClip::End(double fileDuration) const
	{
		if (Length >= 0.0)
		{
			return Start + Length;
		}

		return fileDuration > 0.0 ? Start + std::max(fileDuration - FileOffset, 0.0) : 1.0e30;
	}

	float AudioClip::GainAt(double time, double fileDuration) const
	{
		const double end = End(fileDuration);

		if (Muted || !std::isfinite(time) || time < Start || time >= end)
		{
			return 0.0f;
		}

		float gain = std::max(FiniteF(Gain, 1.0f), 0.0f);

		if (FadeIn > 0.0)
		{
			gain *= Smoothstep((time - Start) / FadeIn);
		}

		if (FadeOut > 0.0 && end < 1.0e29)
		{
			gain *= Smoothstep((end - time) / FadeOut);
		}

		return gain;
	}

	double SequenceSpan::ItemTime(double time) const
	{
		const double t = In + std::clamp(Finite(time, Start) - Start, 0.0, std::max(End - Start, 0.0)) * Speed;
		return High > Low ? std::clamp(t, Low, High) : t; // No range (a span made by hand): as is.
	}

	std::vector<SequenceSpan> ReplaySequence::Layout(std::span<const double> itemLengths) const
	{
		std::vector<SequenceSpan> spans;
		spans.reserve(Items.size());

		for (std::size_t i = 0; i < Items.size(); ++i)
		{
			const SequenceItem& item = Items[i];
			const double length = i < itemLengths.size() ? std::max(Finite(itemLengths[i], 0.0), 0.0) : 0.0;
			const double in = std::clamp(Finite(item.In, 0.0), 0.0, length);
			const double out = Finite(item.Out, -1.0) > in ? std::min(item.Out, length) : length;
			const double speed = Finite(item.Speed, 1.0);
			const double span = std::max(out - in, 0.0);
			const double duration = Finite(item.Length, -1.0) >= 0.0 ? item.Length : (speed == 0.0 ? span : span / std::abs(speed));
			double start = spans.empty() ? 0.0 : spans.back().End;

			if (!spans.empty() && item.Enter.Kind == TransitionKind::Crossfade && item.Enter.Duration > 0.0)
			{
				const double previous = spans.back().End - spans.back().Start;
				start -= std::min({ item.Enter.Duration, previous * 0.5, duration * 0.5 });
			}

			spans.push_back({ start, start + duration, speed < 0.0 ? out : in, speed, in, std::max(in, out) });
		}

		return spans;
	}

	SequenceSample ReplaySequence::Sample(const std::vector<SequenceItem>& items, std::span<const SequenceSpan> spans, double time)
	{
		SequenceSample s;
		const std::size_t n = std::min(items.size(), spans.size());

		if (n == 0)
		{
			return s;
		}

		time = Finite(time, 0.0);
		std::size_t i = 0;

		while (i + 1 < n && spans[i + 1].Start <= time)
		{
			++i;
		}

		const auto itemTime = [&](std::size_t k)
		{
			return spans[k].ItemTime(time);
		};

		if (i > 0 && items[i].Enter.Kind == TransitionKind::Crossfade && time < spans[i - 1].End)
		{
			const double overlap = spans[i - 1].End - spans[i].Start;
			s.Primary = static_cast<int>(i - 1);
			s.Secondary = static_cast<int>(i);
			s.PrimaryTime = itemTime(i - 1);
			s.SecondaryTime = itemTime(i);
			s.Weight = overlap > 0.0 ? static_cast<float>(std::clamp((time - spans[i].Start) / overlap, 0.0, 1.0)) : 1.0f;
			return s;
		}

		s.Primary = static_cast<int>(i);
		s.PrimaryTime = itemTime(i);

		// Fading in from this item's Enter colour.
		if (const double half = FadeHalf(items[i], spans, i); half > 0.0 && time < spans[i].Start + half)
		{
			s.FadeColor = items[i].Enter.Color;
			s.FadeAmount = static_cast<float>(std::clamp(1.0 - (time - spans[i].Start) / half, 0.0, 1.0));
		}

		// Fading out toward the next item's.
		if (i + 1 < n)
		{
			if (const double half = FadeHalf(items[i + 1], spans, i + 1); half > 0.0 && time >= spans[i].End - half)
			{
				s.FadeColor = items[i + 1].Enter.Color;
				s.FadeAmount = static_cast<float>(std::clamp((time - (spans[i].End - half)) / half, 0.0, 1.0));
			}
		}

		return s;
	}

	Json ReplaySequence::ToJson() const
	{
		Json items = Json::MakeArray();

		for (const SequenceItem& item : Items)
		{
			Json j = Json::MakeObject();
			j["name"] = item.Name;
			j["recording"] = item.Recording;

			if (!item.Project.empty())
			{
				j["project"] = item.Project;
			}

			j["in"] = item.In;

			if (item.Out > item.In)
			{
				j["out"] = item.Out;
			}

			if (item.Speed != 1.0)
			{
				j["speed"] = item.Speed;
			}

			if (item.Length >= 0.0)
			{
				j["length"] = item.Length;
			}

			Json t = Json::MakeObject();
			t["kind"] = ToString(item.Enter.Kind);
			t["duration"] = item.Enter.Duration;
			t["color"] = Replay::ToJson(item.Enter.Color);

			if (item.Enter.Strength > 0.0f)
			{
				t["strength"] = item.Enter.Strength;
			}

			if (item.Enter.Angle != 0.0f)
			{
				t["angle"] = item.Enter.Angle;
			}

			j["transition"] = std::move(t);
			items.Push(std::move(j));
		}

		Json root = Json::MakeObject();
		root["version"] = 1;
		root["items"] = std::move(items);

		if (!Audio.empty())
		{
			Json audio = Json::MakeArray();

			for (const AudioClip& clip : Audio)
			{
				audio.Push(AudioClipJson(clip));
			}

			root["audio"] = std::move(audio);
		}

		if (!Effects.Empty())
		{
			Json effects = Json::MakeObject();

			for (const auto& [name, track] : Effects.Floats)
			{
				effects[name] = Replay::ToJson(track);
			}

			for (const auto& [name, track] : Effects.Colors)
			{
				effects[name] = Replay::ToJson(track);
			}

			root["effects"] = std::move(effects);
		}

		if (!Lut.empty())
		{
			root["lut"] = Lut;
		}

		if (!Fx.empty())
		{
			Json fx = Json::MakeArray();

			for (const FxEvent& e : Fx)
			{
				fx.Push(Replay::ToJson(e));
			}

			root["fx"] = std::move(fx);
		}

		return root;
	}

	ReplaySequence ReplaySequence::FromJson(const Json& json)
	{
		if (!json.IsObject() || !json["items"].IsArray())
		{
			throw std::runtime_error("a sequence is an object with an 'items' array");
		}

		ReplaySequence sequence;

		for (const Json& j : json["items"].GetArray())
		{
			SequenceItem item;
			item.Name = j["name"].AsString();
			item.Recording = j["recording"].AsString();

			if (item.Recording.empty())
			{
				throw std::runtime_error("a sequence item has no recording");
			}

			item.Project = j["project"].AsString();
			item.In = std::max(Finite(j["in"].AsNumber(0.0), 0.0), 0.0);
			item.Out = Finite(j["out"].AsNumber(-1.0), -1.0);
			item.Speed = Finite(j["speed"].AsNumber(1.0), 1.0);
			item.Length = Finite(j["length"].AsNumber(-1.0), -1.0);
			const Json& t = j["transition"];

			if (t.IsObject())
			{
				if (!ParseTransitionKind(t["kind"].AsString("cut"), item.Enter.Kind))
				{
					throw std::runtime_error("transition kind must be cut, crossfade, fade, whip_pan, zoom_blur or flash");
				}

				item.Enter.Duration = std::max(Finite(t["duration"].AsNumber(0.0), 0.0), 0.0);
				item.Enter.Color = Vec3FromJson(t["color"]);
				item.Enter.Strength = std::max(FiniteF(t["strength"].AsFloat(0.0f)), 0.0f);
				item.Enter.Angle = FiniteF(t["angle"].AsFloat(0.0f));
			}

			sequence.Items.push_back(std::move(item));
		}

		sequence.Lut = json["lut"].AsString();

		for (const Json& j : json["fx"].GetArray())
		{
			sequence.Fx.push_back(FxEventFromJson(j));
		}

		if (json["audio"].IsArray())
		{
			for (const Json& j : json["audio"].GetArray())
			{
				sequence.Audio.push_back(AudioClipFromJson(j));
			}
		}

		if (json["effects"].IsObject())
		{
			for (const auto& [name, track] : json["effects"].GetObject())
			{
				if (EffectTracks::IsFloatChannel(name))
				{
					sequence.Effects.Floats[name] = FloatTrackFromJson(track);
				}
				else if (EffectTracks::IsColorChannel(name))
				{
					sequence.Effects.Colors[name] = Vec3TrackFromJson(track);
				}
				else
				{
					throw std::runtime_error("unknown effect channel '" + name + "'");
				}
			}
		}

		return sequence;
	}

	bool ReplaySequence::Save(const std::filesystem::path& path) const
	{
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out << ToJson().Dump(2) << '\n';
		return static_cast<bool>(out);
	}

	bool ReplaySequence::Load(const std::filesystem::path& path, std::string* error)
	{
		std::ifstream in(path, std::ios::binary);

		if (!in)
		{
			if (error)
			{
				*error = "cannot open " + path.string();
			}

			return false;
		}

		std::stringstream text;
		text << in.rdbuf();

		try
		{
			CopyContent(FromJson(Json::Parse(text.str())));
			undo.clear();
			redo.clear();
			return true;
		}
		catch (const std::exception& e)
		{
			if (error)
			{
				*error = e.what();
			}

			return false;
		}
	}

	void ReplaySequence::CopyContent(const ReplaySequence& other)
	{
		Items = other.Items;
		Audio = other.Audio;
		Effects = other.Effects;
		Lut = other.Lut;
		Fx = other.Fx;
	}

	std::uint32_t ReplaySequence::NextFxId() const
	{
		std::uint32_t id = 1;

		for (const FxEvent& e : Fx)
		{
			id = std::max(id, e.Id + 1);
		}

		return id;
	}

	void ReplaySequence::Checkpoint()
	{
		undo.push_back(ToJson().Dump());
		redo.clear();

		if (undo.size() > MaxHistory)
		{
			undo.erase(undo.begin());
		}
	}

	bool ReplaySequence::Undo()
	{
		if (undo.empty())
		{
			return false;
		}

		redo.push_back(ToJson().Dump());
		CopyContent(FromJson(Json::Parse(undo.back())));
		undo.pop_back();
		return true;
	}

	bool ReplaySequence::Redo()
	{
		if (redo.empty())
		{
			return false;
		}

		undo.push_back(ToJson().Dump());
		CopyContent(FromJson(Json::Parse(redo.back())));
		redo.pop_back();
		return true;
	}

	bool ReplaySequence::Revert()
	{
		if (undo.empty())
		{
			return false;
		}

		CopyContent(FromJson(Json::Parse(undo.back())));
		undo.pop_back();
		return true;
	}

	// ---- SequencePlayer -------------------------------------------------------------------

	SequencePlayer::~SequencePlayer()
	{
		for (auto& slot : slots)
		{
			if (slot.Opening.valid())
			{
				slot.Opening.wait();
			}
		}

		for (auto& opening : abandoned)
		{
			opening.wait();
		}
	}

	SequencePlayer::Opened SequencePlayer::OpenItem(const SequenceItem& item, const std::filesystem::path& root, const Opener& opener)
	{
		Opened opened;
		auto player = std::make_unique<ReplayPlayer>();
		bool ok = false;

		if (opener)
		{
			ok = opener(*player, item, opened.Error);
		}
		else
		{
			const auto resolve = [&](const std::string& path)
			{
				const std::filesystem::path p(path);
				return p.is_relative() && !root.empty() ? root / p : p;
			};
			ok = player->Open(resolve(item.Recording), &opened.Error) &&
				(item.Project.empty() || player->GetProject().Load(resolve(item.Project), &opened.Error));
		}

		if (ok)
		{
			player->Seek(std::max(item.Speed < 0.0 && item.Out > item.In ? item.Out : item.In, 0.0)); // Where it starts.
			opened.Player = std::move(player);
		}
		else if (opened.Error.empty())
		{
			opened.Error = "cannot open " + item.Recording;
		}

		return opened;
	}

	std::size_t SequencePlayer::GetOpening() const
	{
		return static_cast<std::size_t>(std::count_if(slots.begin(), slots.end(),
			[](const Slot& slot)
			{
				return slot.Opening.valid();
			}));
	}

	bool SequencePlayer::Holds(const ReplayPlayer* player) const
	{
		return player &&
			std::any_of(slots.begin(), slots.end(),
				[&](const Slot& slot)
				{
					return slot.Player.get() == player;
				});
	}

	void SequencePlayer::Request(std::size_t index)
	{
		if (slots.size() != sequence.Items.size())
		{
			Changed();
		}

		Slot& slot = slots[index];

		if (slot.Tried)
		{
			return;
		}

		const SequenceItem& item = sequence.Items[index];
		slot.Tried = true;
		slot.Recording = item.Recording;
		slot.Project = item.Project;
		slot.Error.clear();
		slot.Opening = std::async(std::launch::async,
			[item, root = root, opener = opener]
			{
				return OpenItem(item, root, opener);
			});
	}

	void SequencePlayer::Adopt(Slot& slot, bool wait)
	{
		if (!slot.Opening.valid() || (!wait && slot.Opening.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
		{
			return;
		}

		Opened opened = slot.Opening.get();
		slot.Player = std::move(opened.Player);
		slot.Error = std::move(opened.Error);
		layoutDirty = true; // Its length is known now.
	}

	ReplayPlayer* SequencePlayer::TryPlayer(std::size_t index)
	{
		if (!background)
		{
			return GetPlayer(index);
		}

		if (index >= sequence.Items.size())
		{
			return nullptr;
		}

		Request(index);
		Slot& slot = slots[index];
		Adopt(slot, false);
		return slot.Player.get();
	}

	void SequencePlayer::Changed()
	{
		// Players follow their recording when items move; changed items reopen.
		std::vector<Slot> old = std::move(slots);
		slots.clear();
		slots.resize(sequence.Items.size());

		for (std::size_t i = 0; i < sequence.Items.size(); ++i)
		{
			const SequenceItem& item = sequence.Items[i];
			const auto found = std::find_if(old.begin(), old.end(),
				[&](const Slot& s)
				{
					return s.Tried && s.Recording == item.Recording && s.Project == item.Project;
				});

			if (found != old.end())
			{
				slots[i] = std::move(*found);
				found->Tried = false;
			}
		}

		// Opens of items edited away finish on their own (never waited for here).
		for (Slot& slot : old)
		{
			if (slot.Opening.valid())
			{
				abandoned.push_back(std::move(slot.Opening));
			}
		}

		layoutDirty = true;
		const std::uint64_t switches = view.Switches + 1;
		view = {};
		view.Switches = switches;
		++discontinuities;
	}

	ReplayPlayer* SequencePlayer::GetPlayer(std::size_t index)
	{
		if (index >= sequence.Items.size())
		{
			return nullptr;
		}

		if (slots.size() != sequence.Items.size())
		{
			Changed();
		}

		Slot& slot = slots[index];

		if (slot.Opening.valid())
		{
			Adopt(slot, true); // Asked for by name: worth the wait.
		}
		else if (!slot.Tried)
		{
			const SequenceItem& item = sequence.Items[index];
			slot.Tried = true;
			slot.Recording = item.Recording;
			slot.Project = item.Project;
			Opened opened = OpenItem(item, root, opener);
			slot.Player = std::move(opened.Player);
			slot.Error = std::move(opened.Error);
		}

		return slot.Player.get();
	}

	const std::string& SequencePlayer::GetError(std::size_t index) const
	{
		static const std::string none;
		return index < slots.size() ? slots[index].Error : none;
	}

	const std::vector<SequenceSpan>& SequencePlayer::GetSpans()
	{
		if (layoutDirty || spans.size() != sequence.Items.size())
		{
			std::vector<double> lengths;
			bool provisional = false;

			for (std::size_t i = 0; i < sequence.Items.size(); ++i)
			{
				const SequenceItem& item = sequence.Items[i];
				const ReplayPlayer* player = TryPlayer(i);

				if (!player && background && slots[i].Opening.valid())
				{
					// Still opening: its Out stands in for the length until it is known.
					provisional = true;
					lengths.push_back(item.Out > item.In ? item.Out : 0.0);
					continue;
				}

				lengths.push_back(player ? player->GetLength() : 0.0);
			}

			spans = sequence.Layout(lengths);
			layoutDirty = provisional;
		}

		return spans;
	}

	double SequencePlayer::GetLength()
	{
		double length = 0.0;

		for (const SequenceSpan& span : GetSpans())
		{
			length = std::max(length, span.End);
		}

		return length;
	}

	void SequencePlayer::Seek(double newTime)
	{
		time = std::clamp(Finite(newTime, 0.0), 0.0, GetLength());
		++discontinuities;
		Update(0.0);
	}

	void SequencePlayer::Place(int index, double itemTime, double dt)
	{
		ReplayPlayer* player = index >= 0 ? TryPlayer(static_cast<std::size_t>(index)) : nullptr;

		if (!player)
		{
			return;
		}

		const double gap = itemTime - player->GetTime();
		const auto& placed = GetSpans();
		const double speed = static_cast<std::size_t>(index) < placed.size() ? std::abs(placed[static_cast<std::size_t>(index)].Speed) : 1.0;

		// Small forward steps play through (events fire); anything else seeks.
		if (playing && dt > 0.0 && gap > 0.0 && gap <= 2.0 * dt * std::max(speed, 1.0) + 0.05)
		{
			player->SetSpeed(1.0);
			player->Play();
			player->Update(gap);
			player->Pause();
		}

		if (std::abs(itemTime - player->GetTime()) > 1.0e-6)
		{
			player->Seek(itemTime);
		}
	}

	const SequenceView& SequencePlayer::Update(double dt)
	{
		// Finished background opens join (their lengths may move the layout).
		for (Slot& slot : slots)
		{
			Adopt(slot, false);
		}

		std::erase_if(abandoned,
			[](std::future<Opened>& opening)
			{
				return opening.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
			});

		const double length = GetLength();
		dt = Finite(dt, 0.0);

		if (playing && dt > 0.0)
		{
			time += dt;

			// Pulled toward the master clock (the music as heard) so picture follows sound.
			if (clock)
			{
				if (const auto heard = clock(); heard && std::isfinite(*heard) && std::abs(*heard - time) <= MaxClockOffset)
				{
					time += (*heard - time) * std::min(1.0, dt * 10.0);
				}
			}

			if (time >= length)
			{
				time = length;
				playing = false;
			}
		}

		const SequenceSample s = ReplaySequence::Sample(sequence.Items, GetSpans(), time);
		Place(s.Primary, s.PrimaryTime, dt);
		Place(s.Secondary, s.SecondaryTime, dt);

		if (s.Primary != view.PrimaryIndex)
		{
			++view.Switches;
		}

		view.Time = time;
		view.PrimaryIndex = s.Primary;
		view.SecondaryIndex = s.Secondary;
		view.Primary = s.Primary >= 0 ? TryPlayer(static_cast<std::size_t>(s.Primary)) : nullptr;
		view.Secondary = s.Secondary >= 0 ? TryPlayer(static_cast<std::size_t>(s.Secondary)) : nullptr;
		view.Weight = s.Weight;
		view.FadeColor = s.FadeColor;
		view.FadeAmount = s.FadeAmount;
		EffectState transitions = TransitionEffects(sequence.Items, GetSpans(), time);
		transitions.Fade = s.FadeAmount;
		transitions.FadeColor = s.FadeColor;
		view.Effects = CombineEffects(sequence.Effects.Evaluate(time), transitions);
		view.Fx = SampleFx(time);
		Preload(s);
		return view;
	}

	FxState SequencePlayer::SampleFx(double at)
	{
		if (sequence.Fx.empty())
		{
			return {};
		}

		const auto sceneAge = [this](double spawn, double now) -> std::optional<double>
		{
			const auto& placed = GetSpans();
			const SequenceSample s = ReplaySequence::Sample(sequence.Items, placed, spawn);
			const int index = s.Secondary >= 0 && s.Weight >= 0.5f ? s.Secondary : s.Primary;
			const ReplayPlayer* player = index >= 0 ? TryPlayer(static_cast<std::size_t>(index)) : nullptr;

			if (!player || static_cast<std::size_t>(index) >= placed.size())
			{
				return std::nullopt;
			}

			const SequenceSpan& span = placed[static_cast<std::size_t>(index)];
			const ReplayProject& project = player->GetProject();
			return project.ToRecordingTime(span.ItemTime(now)) - project.ToRecordingTime(span.ItemTime(spawn));
		};
		return EvaluateFx(sequence.Fx, at, sceneAge);
	}

	void SequencePlayer::Preload(const SequenceSample& s)
	{
		view.Next = nullptr;
		view.NextIndex = -1;
		const auto& placed = GetSpans();
		const int last = std::max(s.Primary, s.Secondary);
		const std::size_t next = static_cast<std::size_t>(last + 1);

		if (last < 0 || next >= placed.size())
		{
			return;
		}

		if (placed[next].Start - time > PreloadSeconds)
		{
			if (background && placed[next].Start - time <= std::max(OpenAheadSeconds, PreloadSeconds))
			{
				TryPlayer(next); // Opening early; positioned once the preload window comes.
			}

			return;
		}

		ReplayPlayer* player = TryPlayer(next); // Background: pre-rolled once it is open.

		if (!player)
		{
			return;
		}

		// Positioned at its start once (frames decoded), so the cut needs no seek.
		if (std::abs(player->GetTime() - placed[next].In) > 1.0e-6)
		{
			player->Pause();
			player->Seek(placed[next].In);
		}

		view.Next = player;
		view.NextIndex = static_cast<int>(next);

		const auto index = static_cast<std::ptrdiff_t>(next);

		if (preroll && placed[next].Start - time <= prerollSeconds && (prerolled != index || prerolledAt != discontinuities))
		{
			prerolled = index;
			prerolledAt = discontinuities;
			preroll(*player, sequence.Items[next]);
		}
	}

} // namespace Swim::Replay
