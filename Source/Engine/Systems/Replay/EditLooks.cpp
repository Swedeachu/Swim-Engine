#include "Engine/Systems/Replay/EditLooks.h"

#include <algorithm>
#include <cmath>

namespace Swim::Replay
{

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

		EffectParamSpec Toggle(std::string id, std::string name, bool value)
		{
			EffectParamSpec p = Number(std::move(id), std::move(name), value ? 1.0f : 0.0f, 0.0f, 1.0f);
			p.Kind = EffectParamKind::Toggle;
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

		// "mask": which layers an effect applies to (LookMaskChoice).
		EffectParamSpec MaskParam(float value = 0.0f)
		{
			return Number("mask", "Apply To (0 all, 1 world, 2 not viewmodel, 3 viewmodel, 4 players, 5 emissive, 6 projectiles, 7 sky)",
				value, 0.0f, 7.0f);
		}

		Vec3 Lerp(const Vec3& a, const Vec3& b, float t)
		{
			return { a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t };
		}

		float Lerp(float a, float b, float t)
		{
			return a + (b - a) * t;
		}

		// A preset look: grade and look values reached at intensity 1 (from neutral at 0).
		struct LookPreset
		{
			const char* Id;
			const char* Name;
			const char* Description;
			GradeState Grade;
			LookState Look;
		};

		// Mixes a preset onto the state at a strength: amounts and curve values move from
		// neutral toward the preset's; the grade's multiplicative controls multiply in.
		void ApplyPreset(const LookPreset& preset, float k, EffectState& s)
		{
			k = std::clamp(k, 0.0f, 1.0f);
			const GradeState n;
			const GradeState& g = preset.Grade;
			GradeState& o = s.Grade;
			o.Temperature += g.Temperature * k;
			o.Tint += g.Tint * k;
			o.Saturation *= Lerp(1.0f, g.Saturation, k);
			o.Vibrance += g.Vibrance * k;
			o.Contrast *= Lerp(1.0f, g.Contrast, k);

			for (int i = 0; i < 3; ++i)
			{
				o.Lift[i] += g.Lift[i] * k;
				o.Gain[i] *= Lerp(1.0f, g.Gain[i], k);
				o.Gamma[i] *= Lerp(1.0f, g.Gamma[i], k);
				o.ShadowTint[i] += g.ShadowTint[i] * k;
				o.MidTint[i] += g.MidTint[i] * k;
				o.HighlightTint[i] += g.HighlightTint[i] * k;
			}

			o.Shoulder = std::max(o.Shoulder, g.Shoulder * k);
			o.Grain = std::min(o.Grain + g.Grain * k, 1.0f);
			o.Sharpen = std::min(o.Sharpen + g.Sharpen * k, 1.0f);
			(void)n;

			const LookState& p = preset.Look;
			LookState add;
			add.Glow = p.Glow * k;
			add.GlowDeep = p.GlowDeep;
			add.GlowRadius = p.GlowRadius;
			add.GlowThreshold = p.GlowThreshold;
			add.GlowSaturation = p.GlowSaturation;
			add.GlowTint = p.GlowTint;
			add.Halation = p.Halation * k;
			add.HalationThreshold = p.HalationThreshold;
			add.HalationTint = p.HalationTint;
			add.FilmBloom = p.FilmBloom * k;
			add.FilmBloomRadius = p.FilmBloomRadius;
			add.FilmBloomThreshold = p.FilmBloomThreshold;
			add.LensDistortion = p.LensDistortion * k;
			add.LensChromatic = p.LensChromatic * k;
			add.CurveContrast = p.CurveContrast * k;
			add.CurveMatte = p.CurveMatte * k;
			add.CurveBend = Lerp(Vec3{ 0.0f, 0.0f, 0.0f }, p.CurveBend, k);
			add.CurveBlack = p.CurveBlack * k;
			add.CurveWhite = Lerp(1.0f, p.CurveWhite, k);
			s.Look = CombineLooks(s.Look, add);
			s.Vignette = std::clamp(s.Vignette + p.Fog * k, 0.0f, 1.0f); // Presets use Fog as their vignette.
		}

		std::vector<LookPreset> Presets()
		{
			std::vector<LookPreset> list;
			{
				LookPreset p{ "look_teal_orange", "Teal & Orange", "Teal shadows, warm skin and highlights, punchy contrast and a light glow.", {}, {} };
				p.Grade.ShadowTint = { -0.01f, 0.02f, 0.04f };
				p.Grade.HighlightTint = { 0.05f, 0.02f, -0.02f };
				p.Grade.Vibrance = 0.2f;
				p.Look.CurveContrast = 0.25f;
				p.Look.Glow = 0.25f;
				p.Look.GlowThreshold = 0.75f;
				list.push_back(p);
			}
			{
				LookPreset p{ "look_film_print", "Film Print", "Halation around highlights, a soft bloom, faded blacks and grain.", {}, {} };
				p.Grade.Temperature = 8.0f;
				p.Grade.Saturation = 0.9f;
				p.Grade.Grain = 0.18f;
				p.Grade.Shoulder = 0.3f;
				p.Look.Halation = 0.6f;
				p.Look.FilmBloom = 0.2f;
				p.Look.CurveContrast = 0.2f;
				p.Look.CurveMatte = 0.04f;
				list.push_back(p);
			}
			{
				LookPreset p{ "look_dreamy", "Dreamy Glow", "A misty bloom and a wide glow over lifted, softened colours.", {}, {} };
				p.Grade.Saturation = 0.85f;
				p.Grade.Temperature = 5.0f;
				p.Look.FilmBloom = 0.5f;
				p.Look.FilmBloomRadius = 0.8f;
				p.Look.Glow = 0.6f;
				p.Look.GlowThreshold = 0.5f;
				p.Look.GlowRadius = 0.8f;
				p.Look.CurveMatte = 0.06f;
				list.push_back(p);
			}
			{
				LookPreset p{ "look_cold_steel", "Cold Steel", "Cool, desaturated and contrasty, blue in the shadows.", {}, {} };
				p.Grade.Temperature = -30.0f;
				p.Grade.Saturation = 0.7f;
				p.Look.CurveContrast = 0.35f;
				p.Look.CurveBend = { -0.05f, 0.0f, 0.15f };
				list.push_back(p);
			}
			{
				LookPreset p{ "look_neon_night", "Neon Night", "Rich colour, a saturated deep glow and a hint of lens fringing.", {}, {} };
				p.Grade.Vibrance = 0.4f;
				p.Grade.Tint = 8.0f;
				p.Look.Glow = 1.2f;
				p.Look.GlowThreshold = 0.55f;
				p.Look.GlowSaturation = 1.6f;
				p.Look.GlowRadius = 0.6f;
				p.Look.CurveContrast = 0.3f;
				p.Look.LensChromatic = 0.01f;
				list.push_back(p);
			}
			{
				LookPreset p{ "look_bleach_bypass", "Bleach Bypass", "Silvery, low saturation and hard contrast.", {}, {} };
				p.Grade.Saturation = 0.45f;
				p.Look.CurveContrast = 0.5f;
				p.Look.CurveBlack = 0.03f;
				list.push_back(p);
			}
			{
				LookPreset p{ "look_vintage_lens", "Vintage Lens", "An old lens: barrel distortion, edge fringing, halation, dark corners and faded blacks.", {}, {} };
				p.Grade.Temperature = 15.0f;
				p.Grade.Grain = 0.25f;
				p.Look.LensDistortion = 0.12f;
				p.Look.LensChromatic = 0.015f;
				p.Look.Halation = 0.4f;
				p.Look.CurveMatte = 0.08f;
				p.Look.Fog = 0.4f;
				list.push_back(p);
			}
			{
				LookPreset p{ "look_hyper_clean", "Hyper Clean", "Crisp and bright: a gentle S curve, sharpening and a tight glow.", {}, {} };
				p.Grade.Sharpen = 0.3f;
				p.Grade.Vibrance = 0.15f;
				p.Look.CurveContrast = 0.15f;
				p.Look.Glow = 0.3f;
				p.Look.GlowDeep = false;
				p.Look.GlowRadius = 0.3f;
				p.Look.GlowThreshold = 0.8f;
				list.push_back(p);
			}
			return list;
		}

	} // namespace

	std::uint32_t LookMaskChoice(float choice)
	{
		constexpr std::uint32_t viewmodel = 1u << 1;
		constexpr std::uint32_t entity = 1u << 2;
		constexpr std::uint32_t player = 1u << 3;

		switch (static_cast<int>(std::lround(choice)))
		{
		case 1:
			return LookMaskAll & ~(viewmodel | entity | player);
		case 2:
			return LookMaskAll & ~viewmodel;
		case 3:
			return viewmodel;
		case 4:
			return entity | player;
		case 5:
			return 1u << 5;
		case 6:
			return 1u << 4;
		case 7:
			return 1u << 8;
		default:
			return LookMaskAll;
		}
	}

	void AppendLookEffects(std::vector<EffectSpec>& list)
	{
		const auto add = [&](std::string id, std::string name, std::string category, std::string description, std::string thumbnail,
							 std::vector<EffectParamSpec> params, std::function<void(const EffectParamValues&, EffectState&)> apply)
		{
			list.push_back({ std::move(id), std::move(name), std::move(category), std::move(description), std::move(thumbnail),
				std::move(params), std::move(apply) });
		};

		// Light.
		add("glow", "S Glow", "Light",
			"A tight glow around the bright parts, tinted, optionally only on some layers (the map but not the gun).", "glow",
			{ Number("amount", "Intensity", 0.6f, 0.0f, 4.0f), Number("threshold", "Threshold", 0.7f, 0.0f, 1.0f),
				Number("radius", "Radius", 0.4f, 0.0f, 1.0f), Number("exposure", "Exposure", 0.0f, -4.0f, 4.0f, "stops"),
				Color("tint", "Tint", { 1.0f, 1.0f, 1.0f }), Number("saturation", "Saturation", 1.0f, 0.0f, 3.0f), MaskParam() },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.Glow = v.Get("amount", 0.6f);
				l.GlowDeep = false;
				l.GlowThreshold = v.Get("threshold", 0.7f);
				l.GlowRadius = v.Get("radius", 0.4f);
				l.GlowExposure = v.Get("exposure");
				l.GlowTint = v.Color("tint");
				l.GlowSaturation = v.Get("saturation", 1.0f);
				l.GlowMask = LookMaskChoice(v.Get("mask"));
				s.Look = CombineLooks(s.Look, l);
			});
		add("halation", "Halation", "Light", "Red-orange light bleeding around highlights, as on film.", "glow",
			{ Number("amount", "Amount", 0.6f, 0.0f, 2.0f), Number("threshold", "Threshold", 0.7f, 0.0f, 1.0f),
				Number("radius", "Radius", 0.35f, 0.0f, 1.0f), Color("tint", "Tint", { 1.0f, 0.3f, 0.08f }) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.Halation = v.Get("amount", 0.6f);
				l.HalationThreshold = v.Get("threshold", 0.7f);
				l.HalationRadius = v.Get("radius", 0.35f);
				l.HalationTint = v.Color("tint", { 1.0f, 0.3f, 0.08f });
				s.Look = CombineLooks(s.Look, l);
			});
		add("film_bloom", "Film Bloom", "Light", "A soft mist over the frame from its highlights, like a diffusion filter.", "glow",
			{ Number("amount", "Amount", 0.35f, 0.0f, 1.0f), Number("radius", "Radius", 0.6f, 0.0f, 1.0f),
				Number("threshold", "Threshold", 0.35f, 0.0f, 1.0f) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.FilmBloom = v.Get("amount", 0.35f);
				l.FilmBloomRadius = v.Get("radius", 0.6f);
				l.FilmBloomThreshold = v.Get("threshold", 0.35f);
				s.Look = CombineLooks(s.Look, l);
			});
		add("god_rays", "God Rays", "Light", "Shafts of light from the sun (or a point) through the gaps in the scene.", "flare",
			{ Number("amount", "Amount", 0.8f, 0.0f, 2.0f), Toggle("sun", "Follow Sun", true), Number("center_x", "Center X", 0.5f, -0.5f, 1.5f),
				Number("center_y", "Center Y", 0.2f, -0.5f, 1.5f), Number("length", "Length", 0.6f, 0.0f, 1.0f),
				Number("threshold", "Threshold", 0.5f, 0.0f, 1.0f), Color("tint", "Tint", { 1.0f, 0.9f, 0.75f }) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.GodRays = v.Get("amount", 0.8f);
				l.GodRaysSun = v.Get("sun", 1.0f) > 0.5f;
				l.GodRaysCenter = { v.Get("center_x", 0.5f), v.Get("center_y", 0.2f) };
				l.GodRaysLength = v.Get("length", 0.6f);
				l.GodRaysThreshold = v.Get("threshold", 0.5f);
				l.GodRaysTint = v.Color("tint", { 1.0f, 0.9f, 0.75f });
				s.Look = CombineLooks(s.Look, l);
			});
		add("trails", "Projectile Trails", "Light",
			"Glowing trails along the recorded paths of projectiles (or players, or every tagged node).", "streak",
			{ Number("amount", "Intensity", 1.0f, 0.0f, 4.0f), Number("seconds", "Length", 0.5f, 0.05f, 2.0f, "s"),
				Number("width", "Width", 3.0f, 0.5f, 20.0f, "px"), Number("glow", "Glow", 4.0f, 0.0f, 12.0f),
				Color("color", "Color", { 1.0f, 0.6f, 0.2f }),
				Number("nodes", "Nodes (0 projectiles, 1 players, 2 entities and players, 3 every tagged node)", 0.0f, 0.0f, 3.0f) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.Trails = v.Get("amount", 1.0f);
				l.TrailSeconds = v.Get("seconds", 0.5f);
				l.TrailWidth = v.Get("width", 3.0f);
				l.TrailGlow = v.Get("glow", 4.0f);
				l.TrailColor = v.Color("color", { 1.0f, 0.6f, 0.2f });
				const int nodes = static_cast<int>(std::lround(v.Get("nodes")));
				l.TrailMask = nodes == 1 ? 1u << 3 : nodes == 2 ? (1u << 2) | (1u << 3) : nodes == 3 ? 0xfeu : 1u << 4;
				s.Look = CombineLooks(s.Look, l);
			});

		// Distort.
		add("lens_distortion", "Lens Distortion", "Distort",
			"Barrel (above 0) or pincushion bending with optics compensation, an edge warp for fast zooms and edge fringing.", "zoom",
			{ Number("distortion", "Distortion", 0.15f, -0.3f, 1.0f), Toggle("compensate", "Optics Compensation", true),
				Number("edge_warp", "Edge Warp", 0.0f, 0.0f, 1.0f), Number("chromatic", "Edge Chromatic", 0.0f, 0.0f, 0.05f) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.LensDistortion = v.Get("distortion", 0.15f);
				l.LensCompensate = v.Get("compensate", 1.0f) > 0.5f;
				l.LensEdgeWarp = v.Get("edge_warp");
				l.LensChromatic = v.Get("chromatic");
				s.Look = CombineLooks(s.Look, l);
			});
		add("edge_chromatic", "Edge Chromatic Aberration", "Distort", "Colour fringes that grow toward the edges, none in the centre.",
			"split", { Number("amount", "Amount", 0.015f, 0.0f, 0.05f) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.LensChromatic = v.Get("amount", 0.015f);
				s.Look = CombineLooks(s.Look, l);
			});

		// Color Correction.
		add("contrast_curves", "Contrast Curves", "Color Correction",
			"Levels, an S curve (or its inverse) around a pivot, per-channel midtone bends and faded blacks.", "color",
			{ Number("contrast", "Contrast", 0.3f, -1.0f, 1.0f), Number("pivot", "Pivot", 0.5f, 0.05f, 0.95f),
				Number("black", "Black Point", 0.0f, 0.0f, 0.5f), Number("white", "White Point", 1.0f, 0.5f, 1.0f),
				Number("red", "Red Midtones", 0.0f, -1.0f, 1.0f), Number("green", "Green Midtones", 0.0f, -1.0f, 1.0f),
				Number("blue", "Blue Midtones", 0.0f, -1.0f, 1.0f), Number("matte", "Matte", 0.0f, 0.0f, 0.3f) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.CurveContrast = v.Get("contrast", 0.3f);
				l.CurvePivot = v.Get("pivot", 0.5f);
				l.CurveBlack = v.Get("black");
				l.CurveWhite = v.Get("white", 1.0f);
				l.CurveBend = { v.Get("red"), v.Get("green"), v.Get("blue") };
				l.CurveMatte = v.Get("matte");
				s.Look = CombineLooks(s.Look, l);
			});

		// Glitch.
		add("pixel_sort", "Pixel Sort", "Glitch", "Runs of pixels in a brightness band smear into sorted streaks; key it on beat drops.",
			"glitch",
			{ Number("amount", "Amount", 1.0f, 0.0f, 1.0f), Number("lower", "Lower Threshold", 0.35f, 0.0f, 1.0f),
				Number("upper", "Upper Threshold", 1.0f, 0.0f, 1.0f), Angle("angle", "Direction", 90.0f),
				Number("length", "Max Length", 0.25f, 0.01f, 1.0f), Toggle("reverse", "Bright First", false), MaskParam() },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.PixelSort = v.Get("amount", 1.0f);
				l.SortLower = v.Get("lower", 0.35f);
				l.SortUpper = v.Get("upper", 1.0f);
				l.SortAngle = v.Get("angle", 90.0f);
				l.SortLength = v.Get("length", 0.25f);
				l.SortReverse = v.Get("reverse") > 0.5f;
				l.SortMask = LookMaskChoice(v.Get("mask"));
				s.Look = CombineLooks(s.Look, l);
			});
		add("datamosh", "Datamosh", "Glitch",
			"The old picture smears along the new motion in blocks, like a stream that lost its key frames.", "glitch",
			{ Number("amount", "Amount", 0.95f, 0.0f, 1.0f), Number("block", "Block Size", 16.0f, 1.0f, 64.0f, "px"),
				Number("motion", "Motion", 1.5f, 0.0f, 8.0f), Number("refresh", "Refresh", 0.03f, 0.0f, 1.0f) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.Datamosh = v.Get("amount", 0.95f);
				l.MoshBlock = v.Get("block", 16.0f);
				l.MoshMotion = v.Get("motion", 1.5f);
				l.MoshRefresh = v.Get("refresh", 0.03f);
				s.Look = CombineLooks(s.Look, l);
			});

		// Scene (uses the recorded depth).
		add("depth_fog", "Depth Fog", "Scene", "Fog that thickens with distance from the camera.", "fog",
			{ Number("amount", "Amount", 0.7f, 0.0f, 1.0f), Number("start", "Start", 8.0f, 0.0f, 500.0f, "m"),
				Number("end", "End", 80.0f, 1.0f, 2000.0f, "m"), Color("color", "Color", { 0.6f, 0.65f, 0.75f }) },
			[](const EffectParamValues& v, EffectState& s)
			{
				LookState l;
				l.Fog = v.Get("amount", 0.7f);
				l.FogStart = v.Get("start", 8.0f);
				l.FogEnd = v.Get("end", 80.0f);
				l.FogColor = v.Color("color", { 0.6f, 0.65f, 0.75f });
				s.Look = CombineLooks(s.Look, l);
			});

		// Looks: presets over the grade and the looks above.
		for (const LookPreset& preset : Presets())
		{
			add(preset.Id, preset.Name, "Looks", preset.Description, "color", { Number("intensity", "Intensity", 1.0f, 0.0f, 1.0f) },
				[preset](const EffectParamValues& v, EffectState& s)
				{
					ApplyPreset(preset, v.Get("intensity", 1.0f), s);
				});
		}
	}

} // namespace Swim::Replay
