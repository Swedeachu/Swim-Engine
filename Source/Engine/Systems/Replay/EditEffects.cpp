#include "Engine/Systems/Replay/EditEffects.h"

#include "Engine/Systems/Replay/EditLooks.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayProject.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		EffectParamSpec Number(std::string id, std::string name, float value, float low, float high, std::string unit = {})
		{
			EffectParamSpec p;
			p.Id = std::move(id);
			p.Name = std::move(name);
			p.Default = value;
			p.Min = low;
			p.Max = high;
			p.Unit = std::move(unit);
			return p;
		}

		EffectParamSpec Angle(std::string id, std::string name, float value)
		{
			EffectParamSpec p = Number(std::move(id), std::move(name), value, -180.0f, 180.0f, "deg");
			p.Kind = EffectParamKind::Angle;
			return p;
		}

		EffectParamSpec Color(std::string id, std::string name, Vec3 value)
		{
			EffectParamSpec p;
			p.Id = std::move(id);
			p.Name = std::move(name);
			p.Kind = EffectParamKind::Color;
			p.DefaultColor = value;
			p.Max = 16.0f;
			return p;
		}

		float Clamp01(float v)
		{
			return std::clamp(v, 0.0f, 1.0f);
		}

		Vec3 Add(const Vec3& a, const Vec3& b)
		{
			return { a[0] + b[0], a[1] + b[1], a[2] + b[2] };
		}

		constexpr double TwoPi = 6.283185307179586;

		// A repeatable random number in [0, 1) for an integer step and channel.
		float Random(std::int64_t step, std::uint32_t channel)
		{
			std::uint64_t x = static_cast<std::uint64_t>(step) * 0x9e3779b97f4a7c15ull + channel * 0xbf58476d1ce4e5b9ull;
			x ^= x >> 31;
			x *= 0x94d049bb133111ebull;
			x ^= x >> 29;
			return static_cast<float>(x >> 40) / 16777216.0f;
		}

		// Smooth value noise in [-1, 1] at t (one random value per whole t, eased between).
		float SmoothNoise(double t, std::uint32_t channel)
		{
			const double floor = std::floor(t);
			const auto step = static_cast<std::int64_t>(floor);
			const float f = static_cast<float>(t - floor);
			const float s = f * f * (3.0f - 2.0f * f);
			const float a = Random(step, channel) * 2.0f - 1.0f;
			const float b = Random(step + 1, channel) * 2.0f - 1.0f;
			return a + (b - a) * s;
		}

		std::uint32_t Seed(const EffectParamValues& v)
		{
			return static_cast<std::uint32_t>(std::max(v.Get("seed"), 0.0f)) * 16u;
		}

		// Effects add onto what the stack built so far: amounts add up (clamped), colours of the
		// stronger amount win, grade controls multiply or add.
		std::vector<EffectSpec> BuildLibrary()
		{
			std::vector<EffectSpec> list;
			const auto add = [&](std::string id, std::string name, std::string category, std::string description, std::string thumbnail,
								 std::vector<EffectParamSpec> params, std::function<void(const EffectParamValues&, EffectState&)> apply)
			{
				list.push_back({ std::move(id), std::move(name), std::move(category), std::move(description), std::move(thumbnail),
					std::move(params), std::move(apply) });
			};

			// Blur & Sharpen.
			add("gaussian_blur", "Gaussian Blur", "Blur & Sharpen", "Softens the whole frame.", "blur",
				{ Number("amount", "Blurriness", 0.3f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.Blur = Clamp01(s.Blur + v.Get("amount"));
				});
			add("directional_blur", "Directional Blur", "Blur & Sharpen", "Streaks the frame along an angle, like a fast pan.", "streak",
				{ Number("length", "Blur Length", 60.0f, 0.0f, 400.0f, "px"), Angle("angle", "Direction", 0.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					if (v.Get("length") > s.MotionBlur)
					{
						s.MotionBlurAngle = v.Get("angle");
					}

					s.MotionBlur = std::max(s.MotionBlur, v.Get("length"));
				});
			add("radial_blur", "Radial Blur", "Blur & Sharpen", "Zooms the frame toward a centre point.", "zoom",
				{ Number("amount", "Amount", 0.3f, 0.0f, 1.0f), Number("center_x", "Center X", 0.5f, 0.0f, 1.0f),
					Number("center_y", "Center Y", 0.5f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.ZoomBlur = Clamp01(s.ZoomBlur + v.Get("amount"));
					s.ZoomCenter = { v.Get("center_x", 0.5f), v.Get("center_y", 0.5f) };
				});
			add("sharpen", "Sharpen", "Blur & Sharpen", "Crisper edges.", "sharpen", { Number("amount", "Amount", 0.3f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.Grade.Sharpen = Clamp01(s.Grade.Sharpen + v.Get("amount"));
				});

			// Color Correction.
			add("lumetri", "Lumetri Color", "Color Correction", "Exposure, white balance, contrast, saturation and the three-way wheels.",
				"color",
				{ Number("exposure", "Exposure", 0.0f, -4.0f, 4.0f, "stops"), Number("temperature", "Temperature", 0.0f, -100.0f, 100.0f),
					Number("tint", "Tint", 0.0f, -100.0f, 100.0f), Number("contrast", "Contrast", 1.0f, 0.0f, 2.0f),
					Number("saturation", "Saturation", 1.0f, 0.0f, 2.0f), Number("vibrance", "Vibrance", 0.0f, -1.0f, 1.0f),
					Number("lift", "Shadows (Lift)", 0.0f, -0.5f, 0.5f), Number("gamma", "Midtones (Gamma)", 1.0f, 0.2f, 3.0f),
					Number("gain", "Highlights (Gain)", 1.0f, 0.0f, 3.0f), Color("shadow_tint", "Shadow Tint", { 0.0f, 0.0f, 0.0f }),
					Color("highlight_tint", "Highlight Tint", { 0.0f, 0.0f, 0.0f }),
					Number("shoulder", "Highlight Roll-off", 0.0f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					GradeState& g = s.Grade;
					s.Exposure += v.Get("exposure");
					g.Temperature = std::clamp(g.Temperature + v.Get("temperature"), -100.0f, 100.0f);
					g.Tint = std::clamp(g.Tint + v.Get("tint"), -100.0f, 100.0f);
					g.Contrast *= v.Get("contrast", 1.0f);
					g.Saturation *= v.Get("saturation", 1.0f);
					g.Vibrance += v.Get("vibrance");
					g.LiftMaster += v.Get("lift");
					g.GammaMaster *= v.Get("gamma", 1.0f);
					g.GainMaster *= v.Get("gain", 1.0f);
					g.ShadowTint = Add(g.ShadowTint, v.Color("shadow_tint", { 0.0f, 0.0f, 0.0f }));
					g.HighlightTint = Add(g.HighlightTint, v.Color("highlight_tint", { 0.0f, 0.0f, 0.0f }));
					g.Shoulder = std::max(g.Shoulder, v.Get("shoulder"));
				});
			add("exposure", "Exposure", "Color Correction", "Brighter or darker, in stops.", "exposure",
				{ Number("stops", "Exposure", 0.5f, -4.0f, 4.0f, "stops") },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.Exposure += v.Get("stops");
				});
			add("black_white", "Black & White", "Color Correction", "Takes the colour out.", "mono",
				{ Number("amount", "Amount", 1.0f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.Grade.Saturation *= 1.0f - Clamp01(v.Get("amount"));
				});
			add("tint", "Tint", "Color Correction", "Covers the frame with a colour.", "tint",
				{ Number("amount", "Amount", 0.3f, 0.0f, 1.0f), Color("color", "Color", { 0.9f, 0.4f, 0.2f }) },
				[](const EffectParamValues& v, EffectState& s)
				{
					if (v.Get("amount") > s.Fade)
					{
						s.FadeColor = v.Color("color");
					}

					s.Fade = Clamp01(std::max(s.Fade, v.Get("amount")));
				});

			// Stylize.
			add("vignette", "Vignette", "Stylize", "Darker corners.", "vignette", { Number("amount", "Amount", 0.4f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.Vignette = Clamp01(s.Vignette + v.Get("amount"));
				});
			add("film_grain", "Film Grain", "Stylize", "Moving film grain.", "grain", { Number("amount", "Amount", 0.3f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.Grade.Grain = Clamp01(s.Grade.Grain + v.Get("amount"));
				});
			add("rgb_split", "RGB Split", "Stylize", "Colour fringes toward the corners (chromatic aberration).", "split",
				{ Number("amount", "Amount", 0.004f, 0.0f, 0.03f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.ChromaticAberration += v.Get("amount");
				});
			add("flash", "Flash", "Stylize", "Adds light of a colour over the frame.", "flash",
				{ Number("amount", "Amount", 0.5f, 0.0f, 1.0f), Color("color", "Color", { 1.0f, 1.0f, 1.0f }) },
				[](const EffectParamValues& v, EffectState& s)
				{
					if (v.Get("amount") > s.Flash)
					{
						s.FlashColor = v.Color("color");
					}

					s.Flash = Clamp01(std::max(s.Flash, v.Get("amount")));
				});
			add("letterbox", "Letterbox", "Stylize", "Cinema bars for a wider picture.", "bars",
				{ Number("amount", "Amount", 1.0f, 0.0f, 1.0f), Number("aspect", "Aspect", 2.39f, 1.0f, 4.0f) },
				[](const EffectParamValues& v, EffectState& s)
				{
					s.Letterbox = Clamp01(std::max(s.Letterbox, v.Get("amount")));
					s.LetterboxAspect = v.Get("aspect", 2.39f);
				});

			// Beat Hits: "hit" is the keyed envelope, "intensity" scales it.
			const auto hits = [&](std::string id, std::string name, std::string description, std::string thumbnail,
								  std::vector<EffectParamSpec> params, std::function<void(const EffectParamValues&, EffectState&)> apply,
								  std::function<void(const EffectParamValues&, double, TransformState&)> move = {})
			{
				params.insert(params.begin(),
					{ Number("hit", "Hit", 0.0f, 0.0f, 1.0f), Number("intensity", "Intensity", DefaultBeatHitIntensity, 0.0f, 2.0f) });
				EffectSpec spec{ std::move(id), std::move(name), "Beat Hits", std::move(description), std::move(thumbnail),
					std::move(params), std::move(apply) };
				spec.Move = std::move(move);
				list.push_back(std::move(spec));
			};
			const auto strength = [](const EffectParamValues& v)
			{
				return v.Get("hit") * v.Get("intensity", DefaultBeatHitIntensity);
			};
			// How fast the envelope moves (peaks mid-way): drives the blur of moving hits.
			const auto motion = [](const EffectParamValues& v)
			{
				const float h = v.Get("hit");
				return 4.0f * h * (1.0f - h) * v.Get("intensity", DefaultBeatHitIntensity);
			};

			hits("beat_zoom_pulse", "Zoom Pulse", "Punches in on the beat and eases back out.", "zoom",
				{ Number("amount", "Zoom", 0.15f, 0.0f, 1.0f) },
				[motion](const EffectParamValues& v, EffectState& s)
				{
					s.ZoomBlur = Clamp01(s.ZoomBlur + 0.25f * motion(v) * v.Get("amount", 0.15f) / 0.15f);
				},
				[strength](const EffectParamValues& v, double, TransformState& t)
				{
					t.Scale *= 1.0f + v.Get("amount", 0.15f) * strength(v);
				});
			hits("beat_shake_hit", "Shake Hit", "A hard camera shake that dies away after the beat.", "shake",
				{ Number("amount", "Amount", 0.03f, 0.0f, 0.2f), Number("frequency", "Frequency", 16.0f, 1.0f, 40.0f, "Hz"),
					Number("rotation", "Rotation", 2.0f, 0.0f, 20.0f, "deg") },
				[strength](const EffectParamValues& v, EffectState& s)
				{
					s.MotionBlur = std::max(s.MotionBlur, 40.0f * strength(v));
				},
				[strength](const EffectParamValues& v, double source, TransformState& t)
				{
					const double w = 2.0 * 3.14159265358979 * v.Get("frequency", 16.0f) * source;
					const float k = strength(v);
					t.X += v.Get("amount", 0.03f) * k * static_cast<float>(std::sin(w) * 0.7 + std::sin(w * 2.31 + 1.3) * 0.3);
					t.Y += v.Get("amount", 0.03f) * k * static_cast<float>(std::sin(w * 1.17 + 0.6) * 0.7 + std::sin(w * 2.73 + 2.1) * 0.3);
					t.Rotation += v.Get("rotation", 2.0f) * k * static_cast<float>(std::sin(w * 0.83 + 0.9));
				});
			hits("beat_flash_hit", "Flash Hit", "A flash of light on the beat.", "flash",
				{ Color("color", "Color", { 1.0f, 1.0f, 1.0f }) },
				[strength](const EffectParamValues& v, EffectState& s)
				{
					const float amount = Clamp01(strength(v));

					if (amount > s.Flash)
					{
						s.FlashColor = v.Color("color");
					}

					s.Flash = std::max(s.Flash, amount);
					s.Exposure += 0.5f * amount;
				});
			hits("beat_rgb_split_hit", "RGB Split Hit", "The colours tear apart on the beat.", "split",
				{ Number("amount", "Amount", 0.015f, 0.0f, 0.05f) },
				[strength](const EffectParamValues& v, EffectState& s)
				{
					s.ChromaticAberration += v.Get("amount", 0.015f) * strength(v);
				});
			hits("beat_blur_pump", "Blur Pump", "The picture blurs on the beat and snaps back into focus.", "blur",
				{ Number("amount", "Amount", 0.6f, 0.0f, 1.0f) },
				[strength](const EffectParamValues& v, EffectState& s)
				{
					s.Blur = Clamp01(s.Blur + v.Get("amount", 0.6f) * strength(v));
				});
			hits("beat_spin_hit", "Spin Hit", "A full spin through the beat with radial blur.", "spin",
				{ Number("angle", "Angle", 360.0f, -1080.0f, 1080.0f, "deg") },
				[motion](const EffectParamValues& v, EffectState& s)
				{
					s.ZoomBlur = Clamp01(s.ZoomBlur + 0.35f * motion(v));
				},
				[](const EffectParamValues& v, double, TransformState& t)
				{
					// The envelope rises to 1 and falls back, so a whole turn ends where it began.
					t.Rotation += v.Get("angle", 360.0f) * v.Get("hit") * std::min(v.Get("intensity", DefaultBeatHitIntensity), 1.0f);
				});

			// Montage: moving looks for edits, each with an intensity (keyable, 0 turns it off)
			// and a speed. Patterns come from the source time, so they repeat on every play.
			const auto montage = [&](std::string id, std::string name, std::string description, std::string thumbnail,
									 std::vector<EffectParamSpec> params,
									 std::function<void(const EffectParamValues&, double, EffectState&)> animate,
									 std::function<void(const EffectParamValues&, double, TransformState&)> move = {})
			{
				params.insert(params.begin(), Number("intensity", "Intensity", 1.0f, 0.0f, 2.0f));
				EffectSpec spec{ std::move(id), std::move(name), "Montage", std::move(description), std::move(thumbnail),
					std::move(params), {} };
				spec.Animate = std::move(animate);
				spec.Move = std::move(move);
				list.push_back(std::move(spec));
			};
			// Twitch: on some steps (frequency a second) the frame jumps, with a colour tear and streak.
			const auto twitch = [](const EffectParamValues& v, double source, std::uint32_t channel)
			{
				const auto step = static_cast<std::int64_t>(std::floor(source * v.Get("frequency", 8.0f)));
				const std::uint32_t seed = Seed(v);
				return Random(step, seed) < 0.5f ? 0.0f : (Random(step, seed + channel) * 2.0f - 1.0f) * v.Get("intensity", 1.0f);
			};

			montage("montage_twitch", "Twitch", "Sudden jittery jumps with a colour tear, like a glitching camera.", "twitch",
				{ Number("frequency", "Frequency", 8.0f, 0.5f, 30.0f, "Hz"), Number("amount", "Amount", 0.04f, 0.0f, 0.3f),
					Number("rotation", "Rotation", 3.0f, 0.0f, 30.0f, "deg"), Number("rgb", "RGB Tear", 0.01f, 0.0f, 0.05f),
					Number("seed", "Seed", 0.0f, 0.0f, 100.0f) },
				[twitch](const EffectParamValues& v, double source, EffectState& s)
				{
					const float k = std::abs(twitch(v, source, 1));
					s.ChromaticAberration += v.Get("rgb", 0.01f) * k;
					s.MotionBlur = std::max(s.MotionBlur, 30.0f * k);
				},
				[twitch](const EffectParamValues& v, double source, TransformState& t)
				{
					const float amount = v.Get("amount", 0.04f);
					t.X += amount * twitch(v, source, 1);
					t.Y += amount * twitch(v, source, 2);
					t.Scale *= 1.0f + amount * std::abs(twitch(v, source, 3));
					t.Rotation += v.Get("rotation", 3.0f) * twitch(v, source, 4);
				});
			montage("montage_wiggle", "Wiggle", "A smooth, random handheld drift.", "wiggle",
				{ Number("frequency", "Frequency", 3.0f, 0.1f, 20.0f, "Hz"), Number("amount", "Amount", 0.03f, 0.0f, 0.3f),
					Number("rotation", "Rotation", 1.5f, 0.0f, 30.0f, "deg"), Number("zoom", "Zoom", 0.02f, 0.0f, 0.3f),
					Number("seed", "Seed", 0.0f, 0.0f, 100.0f) },
				{},
				[](const EffectParamValues& v, double source, TransformState& t)
				{
					const double x = source * v.Get("frequency", 3.0f);
					const std::uint32_t seed = Seed(v);
					const float k = v.Get("intensity", 1.0f);
					t.X += v.Get("amount", 0.03f) * k * SmoothNoise(x, seed + 1);
					t.Y += v.Get("amount", 0.03f) * k * SmoothNoise(x, seed + 2);
					t.Rotation += v.Get("rotation", 1.5f) * k * SmoothNoise(x, seed + 3);
					t.Scale *= 1.0f + v.Get("zoom", 0.02f) * k * (0.5f + 0.5f * SmoothNoise(x, seed + 4));
				});
			montage("montage_s_shake", "S-Shake", "A side-to-side S sway that leans into each turn, with motion blur.", "shake",
				{ Number("speed", "Speed", 2.0f, 0.1f, 20.0f, "Hz"), Number("amount", "Amount", 0.04f, 0.0f, 0.3f),
					Number("rotation", "Rotation", 3.0f, 0.0f, 30.0f, "deg") },
				[](const EffectParamValues& v, double source, EffectState& s)
				{
					// Streaks follow the sideways speed: strongest through the middle of each swing.
					const double w = TwoPi * v.Get("speed", 2.0f) * source;
					const float speed = std::abs(static_cast<float>(std::cos(w))) * v.Get("amount", 0.04f) * v.Get("intensity", 1.0f);
					const float streak = 600.0f * speed;

					if (streak > s.MotionBlur)
					{
						s.MotionBlurAngle = 0.0f;
					}

					s.MotionBlur = std::max(s.MotionBlur, streak);
				},
				[](const EffectParamValues& v, double source, TransformState& t)
				{
					const double w = TwoPi * v.Get("speed", 2.0f) * source;
					const float k = v.Get("intensity", 1.0f);
					const float amount = v.Get("amount", 0.04f) * k;
					t.X += amount * static_cast<float>(std::sin(w));
					t.Y += 0.3f * amount * static_cast<float>(std::sin(2.0 * w));
					t.Rotation -= v.Get("rotation", 3.0f) * k * static_cast<float>(std::sin(w));
				});
			montage("montage_deep_glow", "Deep Glow", "A wide, soft glow out of the bright parts of the frame; can pulse.", "glow",
				{ Number("radius", "Radius", 0.7f, 0.0f, 1.0f), Number("threshold", "Threshold", 0.6f, 0.0f, 4.0f),
					Number("pulse", "Pulse Speed", 0.0f, 0.0f, 20.0f, "Hz"), Number("pulse_depth", "Pulse Depth", 0.5f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, double source, EffectState& s)
				{
					float amount = 0.6f * v.Get("intensity", 1.0f);

					if (const float pulse = v.Get("pulse"); pulse > 0.0f)
					{
						const float wave = 0.5f + 0.5f * static_cast<float>(std::sin(TwoPi * pulse * source));
						amount *= 1.0f - v.Get("pulse_depth", 0.5f) * (1.0f - wave);
					}

					if (amount > s.Glow)
					{
						s.GlowRadius = v.Get("radius", 0.7f);
						s.GlowThreshold = v.Get("threshold", 0.6f);
					}

					s.Glow = Clamp01(s.Glow + amount);
				});
			montage("montage_optical_flare", "Optical Flare", "A lens flare with a streak and ghosts that shimmers.", "flare",
				{ Number("center_x", "Center X", 0.7f, -0.5f, 1.5f), Number("center_y", "Center Y", 0.3f, -0.5f, 1.5f),
					Number("size", "Size", 0.1f, 0.01f, 0.5f), Number("streak", "Streak", 1.0f, 0.0f, 2.0f),
					Color("color", "Color", { 1.0f, 0.8f, 0.6f }), Number("speed", "Shimmer Speed", 6.0f, 0.0f, 30.0f, "Hz"),
					Number("shimmer", "Shimmer", 0.15f, 0.0f, 1.0f) },
				[](const EffectParamValues& v, double source, EffectState& s)
				{
					const float shimmer = v.Get("shimmer", 0.15f) * (0.5f + 0.5f * SmoothNoise(source * v.Get("speed", 6.0f), 7));
					const float amount = std::clamp(v.Get("intensity", 1.0f) * (1.0f - shimmer), 0.0f, 2.0f);

					if (amount > s.Flare)
					{
						s.Flare = amount;
						s.FlareCenter = { v.Get("center_x", 0.7f), v.Get("center_y", 0.3f) };
						s.FlareSize = v.Get("size", 0.1f);
						s.FlareStreak = v.Get("streak", 1.0f);
						s.FlareColor = v.Color("color", { 1.0f, 0.8f, 0.6f });
					}
				});
			montage("montage_lens_flicker", "Lens Flicker", "The light flickers like an old lens or a failing bulb.", "flicker",
				{ Number("speed", "Speed", 12.0f, 0.5f, 40.0f, "Hz"), Number("amount", "Amount", 0.5f, 0.0f, 3.0f, "stops"),
					Number("seed", "Seed", 0.0f, 0.0f, 100.0f) },
				[](const EffectParamValues& v, double source, EffectState& s)
				{
					// Mostly dips, with the odd bright pop.
					const float n = SmoothNoise(source * v.Get("speed", 12.0f), Seed(v) + 5);
					const float k = v.Get("intensity", 1.0f) * v.Get("amount", 0.5f);
					s.Exposure += n < 0.0f ? n * k : 0.35f * n * k;
				});
			montage("montage_chromatic_pulse", "Chromatic Pulse", "The colours split apart and snap back in a steady pulse.", "split",
				{ Number("frequency", "Frequency", 2.0f, 0.1f, 20.0f, "Hz"), Number("amount", "Amount", 0.012f, 0.0f, 0.05f),
					Number("sharpness", "Sharpness", 3.0f, 1.0f, 8.0f) },
				[](const EffectParamValues& v, double source, EffectState& s)
				{
					const float wave = 0.5f + 0.5f * static_cast<float>(std::sin(TwoPi * v.Get("frequency", 2.0f) * source));
					s.ChromaticAberration +=
						v.Get("amount", 0.012f) * v.Get("intensity", 1.0f) * std::pow(wave, v.Get("sharpness", 3.0f));
				});

			// Time: per-pixel motion blur from the renderer's velocity buffer (EffectState::VelocityBlur).
			EffectParamSpec cameraOnly = Number("camera_only", "Camera Only", 0.0f, 0.0f, 1.0f);
			cameraOnly.Kind = EffectParamKind::Toggle;
			add("motion_blur", "Motion Blur", "Time",
				"Real motion blur from how the scene moves: streaks follow the speed ramps, so slow motion stays crisp.", "streak",
				{ Number("amount", "Amount", 1.0f, 0.0f, 4.0f), Number("shutter_angle", "Shutter Angle", 180.0f, 0.0f, 720.0f, "deg"),
					Number("max_blur", "Max Blur", 64.0f, 2.0f, 256.0f, "px"), Number("samples", "Samples", 12.0f, 4.0f, 32.0f), cameraOnly,
					Number("speed_override", "Speed Override", 0.0f, 0.0f, 8.0f, "x") },
				[](const EffectParamValues& v, EffectState& s)
				{
					if (v.Get("amount", 1.0f) > s.VelocityBlur.Amount)
					{
						s.VelocityBlur.Amount = v.Get("amount", 1.0f);
						s.VelocityBlur.ShutterAngle = v.Get("shutter_angle", 180.0f);
						s.VelocityBlur.MaxBlur = v.Get("max_blur", 64.0f);
						s.VelocityBlur.Samples = v.Get("samples", 12.0f);
						s.VelocityBlur.CameraOnly = v.Get("camera_only") >= 0.5f;
						s.VelocityBlur.SpeedOverride = v.Get("speed_override");
					}
				});
			AppendLookEffects(list); // EditLooks.cpp: glow, halation, lens, curves, glitch, Looks...
			return list;
		}

		const std::vector<EffectParamSpec>& TransformChannels()
		{
			static const std::vector<EffectParamSpec> channels{
				Number("position_x", "Position X", 0.0f, -2.0f, 2.0f),
				Number("position_y", "Position Y", 0.0f, -2.0f, 2.0f),
				Number("scale", "Scale", 1.0f, 0.0f, 10.0f),
				Number("scale_x", "Scale Width", 1.0f, 0.0f, 10.0f),
				Number("scale_y", "Scale Height", 1.0f, 0.0f, 10.0f),
				Angle("rotation", "Rotation", 0.0f),
				Number("anchor_x", "Anchor X", 0.5f, -1.0f, 2.0f),
				Number("anchor_y", "Anchor Y", 0.5f, -1.0f, 2.0f),
				Number("opacity", "Opacity", 1.0f, 0.0f, 1.0f),
				Number("crop_left", "Crop Left", 0.0f, 0.0f, 1.0f),
				Number("crop_top", "Crop Top", 0.0f, 0.0f, 1.0f),
				Number("crop_right", "Crop Right", 0.0f, 0.0f, 1.0f),
				Number("crop_bottom", "Crop Bottom", 0.0f, 0.0f, 1.0f),
			};
			return channels;
		}

		Json TracksJson(const std::map<std::string, Track<float>>& numbers, const std::map<std::string, Track<Vec3>>& colors)
		{
			Json j = Json::MakeObject();

			for (const auto& [name, track] : numbers)
			{
				j[name] = ToJson(track);
			}

			for (const auto& [name, track] : colors)
			{
				j[name] = ToJson(track);
			}

			return j;
		}

	} // namespace

	const char* ToString(EffectParamKind kind)
	{
		switch (kind)
		{
		case EffectParamKind::Angle:
			return "angle";
		case EffectParamKind::Color:
			return "color";
		case EffectParamKind::Toggle:
			return "toggle";
		default:
			return "number";
		}
	}

	Json ToJson(const EffectParamSpec& param)
	{
		Json j = Json::MakeObject();
		j["id"] = param.Id;
		j["name"] = param.Name;
		j["kind"] = ToString(param.Kind);

		if (param.Kind == EffectParamKind::Color)
		{
			j["default"] = ToJson(param.DefaultColor);
		}
		else
		{
			j["default"] = param.Default;
			j["min"] = param.Min;
			j["max"] = param.Max;
		}

		if (!param.Unit.empty())
		{
			j["unit"] = param.Unit;
		}

		return j;
	}

	float EffectParamValues::Get(std::string_view id, float fallback) const
	{
		const auto it = Numbers.find(std::string(id));
		return it == Numbers.end() ? fallback : it->second;
	}

	Vec3 EffectParamValues::Color(std::string_view id, Vec3 fallback) const
	{
		const auto it = Colors.find(std::string(id));
		return it == Colors.end() ? fallback : it->second;
	}

	const EffectParamSpec* EffectSpec::FindParam(std::string_view id) const
	{
		for (const EffectParamSpec& p : Params)
		{
			if (p.Id == id)
			{
				return &p;
			}
		}

		return nullptr;
	}

	const std::vector<EffectSpec>& EffectLibrary()
	{
		static const std::vector<EffectSpec> library = BuildLibrary();
		return library;
	}

	const EffectSpec* FindEffect(std::string_view id)
	{
		for (const EffectSpec& e : EffectLibrary())
		{
			if (e.Id == id)
			{
				return &e;
			}
		}

		return nullptr;
	}

	Json ToJson(const EffectSpec& effect)
	{
		Json j = Json::MakeObject();
		j["id"] = effect.Id;
		j["name"] = effect.Name;
		j["folder"] = "Video Effects";
		j["category"] = effect.Category;
		j["description"] = effect.Description;
		j["thumbnail"] = effect.Thumbnail;
		Json params = Json::MakeArray();

		for (const EffectParamSpec& p : effect.Params)
		{
			params.Push(ToJson(p));
		}

		j["params"] = std::move(params);
		return j;
	}

	EffectParamValues ClipEffect::Evaluate(const EffectSpec& spec, double source) const
	{
		EffectParamValues values;

		for (const EffectParamSpec& p : spec.Params)
		{
			if (p.Kind == EffectParamKind::Color)
			{
				const auto it = Colors.find(p.Id);
				const auto keyed = it == Colors.end() ? std::nullopt : it->second.Evaluate(source);
				values.Colors[p.Id] = keyed.value_or(p.DefaultColor);
			}
			else
			{
				const auto it = Numbers.find(p.Id);
				const auto keyed = it == Numbers.end() ? std::nullopt : it->second.Evaluate(source);
				values.Numbers[p.Id] = keyed.value_or(p.Default);
			}
		}

		return values;
	}

	EffectState EvaluateEffectStack(const std::vector<ClipEffect>& stack, double source, EffectState state)
	{
		for (const ClipEffect& effect : stack)
		{
			const EffectSpec* spec = effect.Enabled ? FindEffect(effect.Effect) : nullptr;

			if (!spec || (!spec->Apply && !spec->Animate))
			{
				continue;
			}

			const EffectParamValues values = effect.Evaluate(*spec, source);

			if (spec->Apply)
			{
				spec->Apply(values, state);
			}

			if (spec->Animate)
			{
				spec->Animate(values, source, state);
			}
		}

		return state;
	}

	const std::vector<BeatHitPreset>& BeatHitPresets()
	{
		static const std::vector<BeatHitPreset> presets{
			{ "beat_zoom_pulse", 0.02, 0.3 },
			{ "beat_shake_hit", 0.01, 0.35 },
			{ "beat_flash_hit", 0.01, 0.25 },
			{ "beat_rgb_split_hit", 0.02, 0.2 },
			{ "beat_blur_pump", 0.05, 0.25 },
			{ "beat_spin_hit", 0.15, 0.35 },
		};
		return presets;
	}

	const BeatHitPreset* FindBeatHit(std::string_view effect)
	{
		for (const BeatHitPreset& p : BeatHitPresets())
		{
			if (p.Effect == effect)
			{
				return &p;
			}
		}

		return nullptr;
	}

	TransformState EvaluateClipTransform(const ClipTransform& transform, const std::vector<ClipEffect>& stack, double source)
	{
		TransformState state = transform.Evaluate(source);

		for (const ClipEffect& effect : stack)
		{
			const EffectSpec* spec = effect.Enabled ? FindEffect(effect.Effect) : nullptr;

			if (spec && spec->Move)
			{
				spec->Move(effect.Evaluate(*spec, source), source, state);
			}
		}

		return state;
	}

	bool TransformState::IsIdentity() const
	{
		return *this == TransformState{};
	}

	const std::vector<EffectParamSpec>& ClipTransform::ChannelSpecs()
	{
		return TransformChannels();
	}

	const EffectParamSpec* ClipTransform::FindChannel(std::string_view name)
	{
		for (const EffectParamSpec& p : TransformChannels())
		{
			if (p.Id == name)
			{
				return &p;
			}
		}

		return nullptr;
	}

	TransformState ClipTransform::Evaluate(double source) const
	{
		TransformState s;

		if (Channels.empty())
		{
			return s;
		}

		const auto get = [&](const char* name, float fallback)
		{
			const auto it = Channels.find(name);
			const auto v = it == Channels.end() ? std::nullopt : it->second.Evaluate(source);
			return v && std::isfinite(*v) ? *v : fallback;
		};
		s.X = get("position_x", 0.0f);
		s.Y = get("position_y", 0.0f);
		s.Scale = std::max(get("scale", 1.0f), 0.0f);
		s.ScaleX = std::max(get("scale_x", 1.0f), 0.0f);
		s.ScaleY = std::max(get("scale_y", 1.0f), 0.0f);
		s.Rotation = get("rotation", 0.0f);
		s.AnchorX = get("anchor_x", 0.5f);
		s.AnchorY = get("anchor_y", 0.5f);
		s.Opacity = Clamp01(get("opacity", 1.0f));
		s.CropLeft = Clamp01(get("crop_left", 0.0f));
		s.CropTop = Clamp01(get("crop_top", 0.0f));
		s.CropRight = Clamp01(get("crop_right", 0.0f));
		s.CropBottom = Clamp01(get("crop_bottom", 0.0f));
		return s;
	}

	ClipEffect& AddClipEffect(EditClip& clip, std::string_view effect, std::optional<std::size_t> index)
	{
		if (!FindEffect(effect))
		{
			throw std::invalid_argument("unknown effect " + std::string(effect));
		}

		std::string id;

		for (int n = 1;; ++n)
		{
			id = "fx" + std::to_string(n);

			if (std::none_of(clip.Stack.begin(), clip.Stack.end(),
					[&](const ClipEffect& e)
					{
						return e.Id == id;
					}))
			{
				break;
			}
		}

		ClipEffect added;
		added.Id = id;
		added.Effect = std::string(effect);
		const std::size_t at = std::min(index.value_or(clip.Stack.size()), clip.Stack.size());
		return *clip.Stack.insert(clip.Stack.begin() + static_cast<std::ptrdiff_t>(at), std::move(added));
	}

	ClipEffect& FindClipEffect(EditClip& clip, std::string_view instance)
	{
		for (ClipEffect& e : clip.Stack)
		{
			if (e.Id == instance)
			{
				return e;
			}
		}

		throw std::invalid_argument("the clip has no effect " + std::string(instance));
	}

	void RemoveClipEffect(EditClip& clip, std::string_view instance)
	{
		const ClipEffect& e = FindClipEffect(clip, instance);
		clip.Stack.erase(clip.Stack.begin() + (&e - clip.Stack.data()));
	}

	void MoveClipEffect(EditClip& clip, std::string_view instance, std::size_t index)
	{
		const auto from = static_cast<std::size_t>(&FindClipEffect(clip, instance) - clip.Stack.data());
		ClipEffect moved = std::move(clip.Stack[from]);
		clip.Stack.erase(clip.Stack.begin() + static_cast<std::ptrdiff_t>(from));
		const std::size_t at = std::min(index, clip.Stack.size());
		clip.Stack.insert(clip.Stack.begin() + static_cast<std::ptrdiff_t>(at), std::move(moved));
	}

	void KeyClipEffect(
		EditClip& clip, std::string_view instance, std::string_view param, double source, const Json& value, EaseSpec ease, bool constant)
	{
		ClipEffect& effect = FindClipEffect(clip, instance);
		const EffectSpec* spec = FindEffect(effect.Effect);
		const EffectParamSpec* p = spec ? spec->FindParam(param) : nullptr;

		if (!p)
		{
			throw std::invalid_argument(effect.Effect + " has no parameter " + std::string(param));
		}

		if (p->Kind == EffectParamKind::Color)
		{
			if (!value.IsArray() || value.Size() != 3)
			{
				throw std::invalid_argument(p->Id + " is a colour: give [r, g, b]");
			}

			Vec3 c = Vec3FromJson(value);

			for (float& channel : c)
			{
				channel = std::clamp(std::isfinite(channel) ? channel : 0.0f, 0.0f, p->Max);
			}

			Track<Vec3>& track = effect.Colors[p->Id];

			if (constant)
			{
				track = {};
			}

			track.Set(constant ? 0.0 : source, c, ease);
			return;
		}

		if (!value.IsNumber() || !std::isfinite(value.AsNumber()))
		{
			throw std::invalid_argument(p->Id + " is a number");
		}

		Track<float>& track = effect.Numbers[p->Id];

		if (constant)
		{
			track = {};
		}

		track.Set(constant ? 0.0 : source, std::clamp(value.AsFloat(), p->Min, p->Max), ease);
	}

	void KeyClipTransform(EditClip& clip, std::string_view channel, double source, float value, EaseSpec ease, bool constant)
	{
		const EffectParamSpec* p = ClipTransform::FindChannel(channel);

		if (!p)
		{
			throw std::invalid_argument("unknown transform channel " + std::string(channel));
		}

		if (!std::isfinite(value))
		{
			throw std::invalid_argument("give a finite value");
		}

		Track<float>& track = clip.Transform.Channels[p->Id];

		if (constant)
		{
			track = {};
		}

		track.Set(constant ? 0.0 : source, std::clamp(value, p->Min, p->Max), ease);
	}

	Json ToJson(const ClipEffect& effect)
	{
		Json j = Json::MakeObject();
		j["id"] = effect.Id;
		j["effect"] = effect.Effect;

		if (!effect.Enabled)
		{
			j["enabled"] = false;
		}

		if (!effect.Numbers.empty() || !effect.Colors.empty())
		{
			j["params"] = TracksJson(effect.Numbers, effect.Colors);
		}

		return j;
	}

	ClipEffect ClipEffectFromJson(const Json& j)
	{
		ClipEffect e;
		e.Id = j["id"].AsString();
		e.Effect = j["effect"].AsString();
		e.Enabled = j["enabled"].AsBool(true);

		if (e.Id.empty() || e.Effect.empty())
		{
			throw std::runtime_error("a clip effect needs an id and an effect");
		}

		const EffectSpec* spec = FindEffect(e.Effect);

		if (j["params"].IsObject())
		{
			for (const auto& [name, track] : j["params"].GetObject())
			{
				const EffectParamSpec* p = spec ? spec->FindParam(name) : nullptr;

				// An effect this build does not know keeps its keys as numbers or colours by shape.
				const bool color =
					p ? p->Kind == EffectParamKind::Color : track.IsArray() && track.Size() > 0 && track[std::size_t{ 0 }]["v"].IsArray();

				if (color)
				{
					e.Colors[name] = Vec3TrackFromJson(track);
				}
				else
				{
					e.Numbers[name] = FloatTrackFromJson(track);
				}
			}
		}

		return e;
	}

	Json ToJson(const ClipTransform& transform)
	{
		return TracksJson(transform.Channels, {});
	}

	ClipTransform ClipTransformFromJson(const Json& j)
	{
		ClipTransform t;

		if (!j.IsObject())
		{
			return t;
		}

		for (const auto& [name, track] : j.GetObject())
		{
			if (!ClipTransform::FindChannel(name))
			{
				throw std::runtime_error("unknown transform channel '" + name + "'");
			}

			t.Channels[name] = FloatTrackFromJson(track);
		}

		return t;
	}

	Json ToJson(const TransformState& s)
	{
		Json j = Json::MakeObject();
		j["position_x"] = s.X;
		j["position_y"] = s.Y;
		j["scale"] = s.Scale;
		j["scale_x"] = s.ScaleX;
		j["scale_y"] = s.ScaleY;
		j["rotation"] = s.Rotation;
		j["anchor_x"] = s.AnchorX;
		j["anchor_y"] = s.AnchorY;
		j["opacity"] = s.Opacity;
		j["crop_left"] = s.CropLeft;
		j["crop_top"] = s.CropTop;
		j["crop_right"] = s.CropRight;
		j["crop_bottom"] = s.CropBottom;
		return j;
	}

} // namespace Swim::Replay
