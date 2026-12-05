#include "Engine/Systems/Renderer/Features/ScreenLooks.h"

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <span>
#include <string>

namespace Engine
{

	namespace
	{

		using Float4 = std::array<float, 4>;
		using Swim::Render::GraphTexture;

		constexpr std::uint32_t MaskTableEntries = 8192; // SceneMask.slang's MaskTableSize.
		constexpr std::array<std::string_view, RenderMaskLayerCount> LayerNames{ "world", "viewmodel", "entity", "player",
			"projectile", "emissive", "terrain", "custom", "sky" };

		float Finite(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		float Clamped(float value, float low, float high, float fallback)
		{
			return std::clamp(Finite(value, fallback), low, high);
		}

		// LookBlur.slang's constants.
		struct BlurConstants
		{
			std::uint32_t Size[4];
			Float4 Shape;
			Float4 Tint;
			std::uint32_t Select[4];
		};

		static_assert(sizeof(BlurConstants) == 64);

		// A prefilter and its chain of scales.
		struct ChainDesc
		{
			const char* Name = "Look";
			float Threshold = 0.6f;
			float Knee = 0.15f;
			float Saturation = 1.0f;
			std::array<float, 3> Tint{ 1.0f, 1.0f, 1.0f };
			std::uint32_t Mask = RenderMaskAll;
			std::vector<float> Weights; // One per scale, finest first.
		};

		std::uint32_t Half(std::uint32_t size, std::uint32_t level)
		{
			return std::max(1u, size >> (level + 1u));
		}

		// The prefiltered frame summed over its scales, at half size.
		GraphTexture RecordChain(RenderFeatureContext& context, const ChainDesc& chain, GraphTexture mask, bool maskValid)
		{
			const auto& view = context.View();
			const auto levels = static_cast<std::uint32_t>(chain.Weights.size());
			std::vector<GraphTexture> down;
			down.reserve(levels);

			BlurConstants prefilter{};
			prefilter.Size[0] = Half(view.Width, 0);
			prefilter.Size[1] = Half(view.Height, 0);
			prefilter.Size[2] = view.Width;
			prefilter.Size[3] = view.Height;
			prefilter.Shape = { chain.Threshold, chain.Knee, chain.Saturation, 0.0f };
			prefilter.Tint = { chain.Tint[0], chain.Tint[1], chain.Tint[2], 1.0f };
			prefilter.Select[0] = chain.Mask;
			prefilter.Select[1] = maskValid ? 1u : 0u;
			down.push_back(context.CreateTexture(Swim::Rhi::Format::RGBA16Float, prefilter.Size[0], prefilter.Size[1], chain.Name));
			context.Compute("LookPrefilter")
				.Texture("Color", context.Color())
				.Texture("Mask", mask)
				.Storage("Output", down[0])
				.Constants(prefilter)
				.Dispatch(prefilter.Size[0], prefilter.Size[1]);

			for (std::uint32_t i = 1; i < levels; ++i)
			{
				BlurConstants c{};
				c.Size[0] = Half(view.Width, i);
				c.Size[1] = Half(view.Height, i);
				c.Size[2] = Half(view.Width, i - 1);
				c.Size[3] = Half(view.Height, i - 1);
				down.push_back(context.CreateTexture(Swim::Rhi::Format::RGBA16Float, c.Size[0], c.Size[1], chain.Name));
				context.Compute("LookDown")
					.Texture("Input", down[i - 1])
					.Sampler("LinearClamp")
					.Storage("Output", down[i])
					.Constants(c)
					.Dispatch(c.Size[0], c.Size[1]);
			}

			GraphTexture lower = down[levels - 1];

			for (std::uint32_t n = levels; n-- > 0;)
			{
				const bool hasLower = n + 1 < levels;
				BlurConstants c{};
				c.Size[0] = Half(view.Width, n);
				c.Size[1] = Half(view.Height, n);
				c.Size[2] = Half(view.Width, hasLower ? n + 1 : n);
				c.Size[3] = Half(view.Height, hasLower ? n + 1 : n);
				c.Shape = { chain.Weights[n], hasLower ? 1.0f : 0.0f, 0.0f, 0.0f };
				const auto output = context.CreateTexture(Swim::Rhi::Format::RGBA16Float, c.Size[0], c.Size[1], chain.Name);
				context.Compute("LookUp")
					.Texture("Current", down[n])
					.Texture("Lower", lower)
					.Sampler("LinearClamp")
					.Storage("Output", output)
					.Constants(c)
					.Dispatch(c.Size[0], c.Size[1]);
				lower = output;
			}

			return lower;
		}

		// Scales a frame of this size supports (the smallest at least 2 texels high).
		std::uint32_t MaxLevels(std::uint32_t height, std::uint32_t wanted)
		{
			std::uint32_t levels = 1;

			while (levels < wanted && Half(height, levels) >= 2u)
			{
				++levels;
			}

			return levels;
		}

	} // namespace

	std::string_view ToString(RenderMaskLayer layer)
	{
		const auto i = static_cast<std::uint32_t>(layer);
		return i < LayerNames.size() ? LayerNames[i] : "world";
	}

	std::optional<RenderMaskLayer> ParseRenderMaskLayer(std::string_view name)
	{
		for (std::uint32_t i = 0; i < LayerNames.size(); ++i)
		{
			if (LayerNames[i] == name)
			{
				return static_cast<RenderMaskLayer>(i);
			}
		}

		return std::nullopt;
	}

	std::uint32_t ParseRenderMaskSet(std::string_view text)
	{
		while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
		{
			text.remove_prefix(1);
		}

		const bool invert = !text.empty() && (text.front() == '!' || text.front() == '-');

		if (invert)
		{
			text.remove_prefix(1);
		}

		std::uint32_t set = 0;
		bool any = false;
		std::string word;
		const auto flush = [&]
		{
			if (word == "all")
			{
				set = RenderMaskAll;
				any = true;
			}
			else if (const auto layer = ParseRenderMaskLayer(word))
			{
				set |= RenderMaskBit(*layer);
				any = true;
			}

			word.clear();
		};

		for (const char ch : text)
		{
			if (ch == ',' || std::isspace(static_cast<unsigned char>(ch)))
			{
				flush();
			}
			else
			{
				word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
			}
		}

		flush();
		set = any ? set : RenderMaskAll;
		return invert ? RenderMaskAll & ~set : set;
	}

	std::vector<float> ScreenLooks::GlowWeights(bool deep, float radius, std::uint32_t levels)
	{
		levels = std::max(levels, 1u);
		radius = Clamped(radius, 0.0f, 1.0f, 0.5f);
		std::vector<float> weights(levels, 1.0f);

		if (deep)
		{
			// Each scale weighs ratio times the one finer: below 1 the fine glow dominates,
			// above 1 the wide halo does. The sum stays 1, so the glow's energy is the light
			// above the threshold whatever the radius.
			const float ratio = 0.55f + radius * 1.0f;

			for (std::uint32_t i = 1; i < levels; ++i)
			{
				weights[i] = weights[i - 1] * ratio;
			}
		}

		float sum = 0.0f;

		for (const float w : weights)
		{
			sum += w;
		}

		for (float& w : weights)
		{
			w /= sum;
		}

		return weights;
	}

	std::vector<ScreenLooks::TrailSegment> ScreenLooks::ProjectTrails(
		const std::vector<ScreenLookSettings::Trail>& trails, const RenderFeatureView& view, std::size_t maxSegments)
	{
		std::vector<TrailSegment> segments;
		const auto& m = view.ViewProjection;
		const float width = float(view.Width);
		const float height = float(view.Height);
		const float scale = height / 1080.0f;

		struct Projected
		{
			float X = 0.0f;
			float Y = 0.0f;
			float Depth = 0.0f;
			bool Valid = false;
		};

		const auto project = [&](const std::array<float, 3>& p)
		{
			const float x = m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3];
			const float y = m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7];
			const float z = m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11];
			const float w = m[12] * p[0] + m[13] * p[1] + m[14] * p[2] + m[15];
			Projected out;

			if (!(w > 1.0e-3f) || !std::isfinite(x) || !std::isfinite(y))
			{
				return out;
			}

			out.X = (x / w * 0.5f + 0.5f) * width;
			out.Y = (0.5f - y / w * 0.5f) * height;
			out.Depth = z / w;
			out.Valid = std::abs(out.X) < width * 8.0f && std::abs(out.Y) < height * 8.0f;
			return out;
		};

		for (const auto& trail : trails)
		{
			const std::size_t count = trail.Points.size();

			if (count < 2)
			{
				continue;
			}

			const float core = std::max(Finite(trail.Width, 3.0f), 0.5f) * scale;
			const float halo = core * std::max(Finite(trail.Glow, 4.0f), 0.0f);
			const float intensity = std::max(Finite(trail.Intensity, 1.0f), 0.0f);
			const float fade = Clamped(trail.Fade, 0.0f, 1.0f, 1.0f);
			Projected previous = project(trail.Points[0]);

			for (std::size_t i = 1; i < count && segments.size() < maxSegments; ++i)
			{
				const Projected next = project(trail.Points[i]);

				if (previous.Valid && next.Valid)
				{
					// Brightest at the head (the newest point, last in the list).
					const float along = (float(i) - 0.5f) / float(count - 1);
					const float k = intensity * (1.0f - fade * (1.0f - along));
					TrailSegment segment;
					segment.Points = { previous.X, previous.Y, next.X, next.Y };
					segment.Shape = { previous.Depth, next.Depth, core * (0.5f + 0.5f * along), std::max(halo, 0.5f) };
					segment.Color = { trail.Color[0] * k, trail.Color[1] * k, trail.Color[2] * k, 0.0f };
					segments.push_back(segment);
				}

				previous = next;
			}
		}

		return segments;
	}

	std::optional<GraphTexture> ScreenLooks::RecordMask(RenderFeatureContext& context, const ScreenLookInputs& inputs)
	{
		const auto& view = context.View();

		if (!inputs.ObjectId || view.Width == 0 || view.Height == 0)
		{
			return std::nullopt;
		}

		struct MaskConstants
		{
			std::uint32_t Size[4];
		};

		const auto table = context.CreateBuffer(std::uint64_t(MaskTableEntries) * 2u * sizeof(std::uint32_t), "Render mask table");
		MaskConstants clear{ { MaskTableEntries * 2u, 1, 0, 0 } };
		context.Compute("SceneMaskClear").WriteBuffer("Table", table).Constants(clear).Dispatch(MaskTableEntries * 2u, 1);

		// Without scene objects only feature geometry (ForwardMaskObject) has a layer.
		if (inputs.Instances && inputs.InstanceRows > 0)
		{
			MaskConstants rows{ { inputs.InstanceRows, 1, 0, 0 } };
			context.Compute("SceneMaskTable")
				.Buffer("Instances", *inputs.Instances)
				.StorageBuffer("Table", table)
				.Constants(rows)
				.Dispatch(inputs.InstanceRows, 1);
		}
		const auto mask = context.CreateTexture(Swim::Rhi::Format::R32Uint, view.Width, view.Height, "Render mask");
		MaskConstants pixels{ { view.Width, view.Height, 0, 0 } };
		context.Compute("SceneMask")
			.Texture("ObjectId", *inputs.ObjectId)
			.Texture("Depth", context.Depth())
			.Buffer("Table", table)
			.Storage("Output", mask)
			.Constants(pixels)
			.Dispatch(view.Width, view.Height);
		return mask;
	}

	bool ScreenLooks::Active(const RenderSettings& settings)
	{
		return settings.Looks.Active() || settings.Effects.Glow > 0.0f;
	}

	void ScreenLooks::Record(RenderFeatureContext& context, const ScreenLookInputs& inputs)
	{
		const auto& view = context.View();
		const auto& settings = context.Settings();
		const auto& looks = settings.Looks;

		if (view.Width == 0 || view.Height == 0 || !Active(settings))
		{
			historyValid = false;
			return;
		}

		auto& graph = context.Graph();

		// The glow: the look's own, or the edit's deep glow (RenderSettings::Effects.Glow).
		ScreenLookSettings::GlowLook glow = looks.Glow;

		if (const auto& fx = settings.Effects; fx.Glow > 0.0f && fx.Glow * 1.5f > glow.Amount)
		{
			glow = {};
			glow.Amount = fx.Glow * 1.5f;
			glow.Deep = true;
			glow.Radius = fx.GlowRadius;
			glow.Threshold = std::min(fx.GlowThreshold, 0.95f);
		}

		const bool glowOn = glow.Amount > 0.0f;
		const bool halationOn = looks.Halation.Amount > 0.0f;
		const bool bloomOn = looks.FilmBloom.Amount > 0.0f;
		const bool raysOn = looks.GodRays.Amount > 0.0f;
		const bool sortOn = looks.PixelSort.Amount > 0.0f;

		// The render mask, when an effect selects layers.
		const bool wantsMask = (glowOn && (glow.Mask & RenderMaskAll) != RenderMaskAll) ||
			(raysOn && (looks.GodRays.Mask & RenderMaskAll) != RenderMaskAll) ||
			(sortOn && (looks.PixelSort.Mask & RenderMaskAll) != RenderMaskAll);
		std::optional<GraphTexture> built = wantsMask ? context.Mask() : std::nullopt;

		if (wantsMask && !built)
		{
			built = RecordMask(context, inputs);
		}

		const bool maskValid = built.has_value();
		GraphTexture mask{};

		if (built)
		{
			mask = *built;
		}
		else
		{
			mask = context.CreateTexture(Swim::Rhi::Format::R32Uint, 1, 1, "Render mask (none)");
			context.Compute("LookFillMask").Storage("Output", mask).Dispatch(1, 1);
		}

		// Light: the chains, god rays and trails, composited in one pass.
		const auto frame = context.Color();
		GraphTexture glowLight = frame;
		GraphTexture halationLight = frame;
		GraphTexture bloomLight = frame;
		GraphTexture rayLight = frame;

		if (glowOn)
		{
			ChainDesc chain;
			chain.Name = "Look glow";
			chain.Threshold = Clamped(glow.Threshold, 0.0f, 1.0f, 0.6f);
			chain.Knee = Clamped(glow.Knee, 0.01f, 0.5f, 0.15f);
			chain.Saturation = Clamped(glow.Saturation, 0.0f, 4.0f, 1.0f);
			const float gain = std::exp2(Clamped(glow.Exposure, -8.0f, 8.0f, 0.0f));
			chain.Tint = { glow.Tint[0] * gain, glow.Tint[1] * gain, glow.Tint[2] * gain };
			chain.Mask = glow.Mask;
			const std::uint32_t wanted = glow.Deep ? 8u : 1u + static_cast<std::uint32_t>(std::lround(Clamped(glow.Radius, 0, 1, 0.5f) * 4.0f));
			chain.Weights = GlowWeights(glow.Deep, glow.Radius, MaxLevels(view.Height, wanted));
			glowLight = RecordChain(context, chain, mask, maskValid);
		}

		if (halationOn)
		{
			const auto& h = looks.Halation;
			ChainDesc chain;
			chain.Name = "Look halation";
			chain.Threshold = Clamped(h.Threshold, 0.0f, 1.0f, 0.7f);
			chain.Knee = 0.12f;
			chain.Tint = h.Tint;
			chain.Weights = GlowWeights(true, 0.15f + 0.5f * Clamped(h.Radius, 0.0f, 1.0f, 0.35f), MaxLevels(view.Height, 5u));
			halationLight = RecordChain(context, chain, mask, false);
		}

		if (bloomOn)
		{
			const auto& b = looks.FilmBloom;
			ChainDesc chain;
			chain.Name = "Look film bloom";
			chain.Threshold = Clamped(b.Threshold, 0.0f, 1.0f, 0.35f);
			chain.Knee = 0.35f;
			chain.Weights = GlowWeights(true, 0.3f + 0.7f * Clamped(b.Radius, 0.0f, 1.0f, 0.6f), MaxLevels(view.Height, 7u));
			bloomLight = RecordChain(context, chain, mask, false);
		}

		if (raysOn)
		{
			const auto& r = looks.GodRays;
			std::array<float, 2> light = r.Center;
			float fade = 1.0f;

			if (r.FollowSun)
			{
				const auto sun = view.ProjectDirection(view.SunDirection);
				light = { sun[0], sun[1] };
				fade = sun[2] > 0.0f ? 1.0f : 0.0f;
			}

			struct RayConstants
			{
				std::uint32_t Size[4];
				Float4 Light;
				Float4 Tint;
				std::uint32_t Select[4];
			} c{};

			static_assert(sizeof(RayConstants) == 64);
			c.Size[0] = Half(view.Width, 0);
			c.Size[1] = Half(view.Height, 0);
			c.Size[2] = view.Width;
			c.Size[3] = view.Height;
			c.Light = { Finite(light[0], 0.5f), Finite(light[1], 0.5f), Clamped(r.Length, 0.0f, 1.0f, 0.6f), Clamped(r.Threshold, 0.0f, 1.0f, 0.5f) };
			c.Tint = { r.Tint[0] * fade, r.Tint[1] * fade, r.Tint[2] * fade, maskValid ? 1.0f : 0.0f };
			c.Select[0] = r.Mask;
			rayLight = context.CreateTexture(Swim::Rhi::Format::RGBA16Float, c.Size[0], c.Size[1], "Look god rays");
			context.Compute("LookGodRays")
				.Texture("Color", frame)
				.Texture("Mask", mask)
				.Storage("Output", rayLight)
				.Constants(c)
				.Dispatch(c.Size[0], c.Size[1]);
		}

		const auto segments = ProjectTrails(looks.Trails, view);

		if (glowOn || halationOn || bloomOn || raysOn || !segments.empty())
		{
			struct CompositeConstants
			{
				std::uint32_t Size[4];
				Float4 Amounts;
			} c{};

			c.Size[0] = view.Width;
			c.Size[1] = view.Height;
			c.Size[2] = static_cast<std::uint32_t>(segments.size());
			c.Amounts = { glowOn ? Clamped(glow.Amount, 0.0f, 8.0f, 0.0f) * 2.0f : 0.0f,
				halationOn ? Clamped(looks.Halation.Amount, 0.0f, 4.0f, 0.0f) : 0.0f,
				bloomOn ? Clamped(looks.FilmBloom.Amount, 0.0f, 1.0f, 0.0f) : 0.0f,
				raysOn ? Clamped(looks.GodRays.Amount, 0.0f, 4.0f, 0.0f) : 0.0f };
			std::vector<TrailSegment> upload = segments;

			if (upload.empty())
			{
				upload.emplace_back();
			}

			const auto trails = graph.CreateUpload(std::as_bytes(std::span(upload)), "Look trails", Swim::Rhi::BufferUsage::Storage, 16);
			const auto output = context.CreateColorTarget("Look light");
			context.Compute("LookComposite")
				.Texture("Color", frame)
				.Texture("Glow", glowLight)
				.Texture("Halation", halationLight)
				.Texture("Bloom", bloomLight)
				.Texture("Rays", rayLight)
				.Texture("Depth", context.Depth())
				.Buffer("Trails", trails)
				.Sampler("LinearClamp")
				.Storage("Output", output)
				.Constants(c)
				.Dispatch(view.Width, view.Height);
			context.SetColor(output);
		}

		if (sortOn)
		{
			const auto& s = looks.PixelSort;
			struct SortConstants
			{
				std::uint32_t Size[4];
				Float4 Sort;
				Float4 Dir;
			} c{};

			const float angle = Finite(s.Angle, 90.0f) * 3.14159265f / 180.0f;
			c.Size[0] = view.Width;
			c.Size[1] = view.Height;
			c.Size[2] = s.Mask;
			c.Size[3] = maskValid ? 1u : 0u;
			c.Sort = { Clamped(s.Lower, 0.0f, 1.0f, 0.35f), Clamped(s.Upper, 0.0f, 1.0f, 1.0f),
				Clamped(s.Length, 0.01f, 1.0f, 0.25f) * float(view.Height), Clamped(s.Amount, 0.0f, 1.0f, 0.0f) };
			c.Dir = { std::cos(angle), std::sin(angle), s.Reverse ? 1.0f : 0.0f, 0.0f };
			const auto output = context.CreateColorTarget("Look pixel sort");
			context.Compute("LookPixelSort")
				.Texture("Color", context.Color())
				.Texture("Mask", mask)
				.Storage("Output", output)
				.Constants(c)
				.Dispatch(view.Width, view.Height);
			context.SetColor(output);
		}

		if (looks.Datamosh.Amount > 0.0f && context.Device())
		{
			const auto& m = looks.Datamosh;

			if (!history || historyWidth != view.Width || historyHeight != view.Height)
			{
				Swim::Rhi::TextureDesc desc;
				desc.PixelFormat = Swim::Rhi::Format::RGBA8Unorm;
				desc.Usage = Swim::Rhi::TextureUsage::Sampled | Swim::Rhi::TextureUsage::Storage;
				desc.Extent = { view.Width, view.Height, 1 };
				desc.DebugName = "Datamosh history";
				history = context.Device()->CreateTexture(desc);
				historyWidth = view.Width;
				historyHeight = view.Height;
				historyValid = false;
				historyWritten = false;
			}

			// Only a run of consecutive frames moshes: a gap (the effect was off) or a cut starts over.
			const bool valid = historyValid && !view.Cut && view.Frame == lastMoshFrame + 1u;
			const auto held =
				graph.ImportTexture(*history, historyWritten ? Swim::Rhi::ResourceState::ShaderRead : Swim::Rhi::ResourceState::Undefined);
			graph.OnAbandoned(
				[this, wasValid = historyValid, wasWritten = historyWritten, wasFrame = lastMoshFrame]
				{
					historyValid = wasValid;
					historyWritten = wasWritten;
					lastMoshFrame = wasFrame;
				});

			struct MoshConstants
			{
				std::uint32_t Size[4];
				Float4 Mosh;
			} c{};

			const float scale = float(view.Height) / 1080.0f;
			c.Size[0] = view.Width;
			c.Size[1] = view.Height;
			c.Size[2] = valid && historyWritten ? 1u : 0u;
			c.Size[3] = inputs.Velocity ? 1u : 0u;
			c.Mosh = { Clamped(m.Amount, 0.0f, 1.0f, 0.0f), std::max(Clamped(m.Block, 1.0f, 128.0f, 16.0f) * scale, 1.0f),
				Clamped(m.Motion, 0.0f, 8.0f, 1.0f), Clamped(m.Refresh, 0.0f, 1.0f, 0.05f) };
			const auto output = context.CreateColorTarget("Look datamosh");
			// The previous output is read only when it was written (else the frame stands in).
			const auto previous = c.Size[2] != 0u ? held : context.Color();
			context.Compute("LookDatamosh")
				.Texture("Color", context.Color())
				.Texture("History", previous)
				.Texture("Velocity", inputs.Velocity ? *inputs.Velocity : context.Color())
				.Sampler("LinearClamp")
				.Storage("Output", output)
				.Constants(c)
				.Dispatch(view.Width, view.Height);
			struct CopyConstants
			{
				std::uint32_t Size[4];
			} copy{ { view.Width, view.Height, 0, 0 } };
			context.Compute("TransitionCapture").Texture("Color", output).Storage("Output", held).Constants(copy).Dispatch(view.Width, view.Height);
			graph.Export(held, Swim::Rhi::ResourceState::ShaderRead);
			context.SetColor(output);
			historyValid = true;
			historyWritten = true;
			lastMoshFrame = view.Frame;
		}
		else
		{
			historyValid = false;
		}

		const bool lensOn = looks.LensActive();
		const bool curvesOn = looks.CurvesActive();

		if (lensOn || curvesOn)
		{
			const auto& l = looks.Lens;
			const auto& k = looks.Curves;
			struct FinishConstants
			{
				std::uint32_t Size[4];
				Float4 Lens;
				Float4 Center;
				Float4 Levels;
				Float4 Bend;
			} c{};

			const float distortion = Clamped(l.Distortion, -0.3f, 1.0f, 0.0f);
			c.Size[0] = view.Width;
			c.Size[1] = view.Height;
			c.Size[2] = (lensOn ? 1u : 0u) | (curvesOn ? 2u : 0u);
			// Optics compensation: a barrel lens reads the corners at 1 + k; scaling by its
			// inverse keeps them on the frame.
			c.Lens = { distortion, l.Compensate && distortion > 0.0f ? 1.0f / (1.0f + distortion) : 1.0f,
				Clamped(l.EdgeWarp, 0.0f, 1.0f, 0.0f), Clamped(l.EdgeChromatic, 0.0f, 0.1f, 0.0f) };
			c.Center = { Clamped(l.Center[0], 0.0f, 1.0f, 0.5f), Clamped(l.Center[1], 0.0f, 1.0f, 0.5f), float(view.Width) / float(view.Height), 0.0f };
			c.Levels = { Clamped(k.BlackPoint, 0.0f, 0.9f, 0.0f), Clamped(k.WhitePoint, 0.1f, 1.0f, 1.0f), Clamped(k.Contrast, -1.0f, 1.0f, 0.0f),
				Clamped(k.Pivot, 0.05f, 0.95f, 0.5f) };
			c.Bend = { Clamped(k.Bend[0], -1.0f, 1.0f, 0.0f), Clamped(k.Bend[1], -1.0f, 1.0f, 0.0f), Clamped(k.Bend[2], -1.0f, 1.0f, 0.0f),
				Clamped(k.Matte, 0.0f, 0.5f, 0.0f) };
			const auto output = context.CreateColorTarget("Look finish");
			context.Compute("LookFinish")
				.Texture("Color", context.Color())
				.Sampler("LinearClamp")
				.Storage("Output", output)
				.Constants(c)
				.Dispatch(view.Width, view.Height);
			context.SetColor(output);
		}
	}

} // namespace Engine
