#include "Engine/Systems/Renderer/Features/ScreenTransition.h"

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Renderer/Runtime/ShaderLibrary.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>

namespace Engine
{

	namespace
	{

		// TransitionParams (Transitions/TransitionCommon.slang).
		struct TransitionParams
		{
			std::uint32_t Size[4];
			float Info[4];
			float Params[16];
			float From[12];
			float To[12];
		};

		static_assert(sizeof(TransitionParams) == 192);

		struct CaptureConstants
		{
			std::uint32_t Size[4];
		};

		float Finite(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		struct DepthConstants
		{
			std::uint32_t Size[4];
			float Params[4];
		};

		// Programs: the placement-only pass runs the dissolve at progress 0.
		constexpr const char* PlacementProgram = "TransitionCrossDissolve";

	} // namespace

	bool ScreenTransition::Active() const
	{
		return !Settings.Program.empty() || Settings.From.From != Source::Live || !Settings.From.Place.IsIdentity();
	}

	bool ScreenTransition::IsHeld(int slot) const
	{
		return slot >= 0 && slot < 2 && held[static_cast<std::size_t>(slot)] && slots[static_cast<std::size_t>(slot)];
	}

	std::array<float, 12> ScreenTransition::PlacementConstants(const Placement& place, float width, float height)
	{
		const auto scaleOf = [](float s)
		{
			s = Finite(s, 1.0f);
			return std::abs(s) < 1.0e-4f ? std::copysign(1.0e-4f, s) : s;
		};
		const float sx = scaleOf(Finite(place.Scale, 1.0f) * Finite(place.ScaleX, 1.0f));
		const float sy = scaleOf(Finite(place.Scale, 1.0f) * Finite(place.ScaleY, 1.0f));
		const float angle = Finite(place.Rotation, 0.0f) * 3.14159265f / 180.0f;
		const float c = std::cos(angle);
		const float s = std::sin(angle);
		width = std::max(width, 1.0f);
		height = std::max(height, 1.0f);

		// Screen pixel p = centre + position + R S (q - anchor), so q = anchor + S^-1 R^T (p - centre - position).
		const float cx = width * (0.5f + Finite(place.X, 0.0f));
		const float cy = height * (0.5f + Finite(place.Y, 0.0f));
		std::array<float, 12> m{};
		m[0] = c / sx;
		m[1] = s * height / (sx * width);
		m[2] = -s * width / (sy * height);
		m[3] = c / sy;
		m[4] = Finite(place.AnchorX, 0.5f) - (c * cx + s * cy) / (sx * width);
		m[5] = Finite(place.AnchorY, 0.5f) - (-s * cx + c * cy) / (sy * height);
		m[6] = std::clamp(Finite(place.Opacity, 1.0f), 0.0f, 1.0f);
		m[7] = std::min(std::abs(sx), std::abs(sy));
		m[8] = std::clamp(Finite(place.CropLeft, 0.0f), 0.0f, 1.0f);
		m[9] = std::clamp(Finite(place.CropTop, 0.0f), 0.0f, 1.0f);
		m[10] = 1.0f - std::clamp(Finite(place.CropRight, 0.0f), 0.0f, 1.0f);
		m[11] = 1.0f - std::clamp(Finite(place.CropBottom, 0.0f), 0.0f, 1.0f);
		return m;
	}

	void ScreenTransition::Record(RenderFeatureContext& context)
	{
		const auto& view = context.View();

		if (view.Width == 0 || view.Height == 0)
		{
			return;
		}

		auto& graph = context.Graph();
		auto* device = context.Device();
		const auto live = context.Color();
		const bool capture = Settings.Capture == 0 || Settings.Capture == 1;
		const auto usesSlot = [&](const Picture& picture)
		{
			return picture.From == Source::Held0 || picture.From == Source::Held1;
		};

		if (device && (capture || usesSlot(Settings.From) || usesSlot(Settings.To)) &&
			(!slots[0] || slotWidth != view.Width || slotHeight != view.Height))
		{
			Swim::Rhi::TextureDesc desc;
			desc.PixelFormat = graph.GetDesc(live).PixelFormat;
			desc.Usage = Swim::Rhi::TextureUsage::Sampled | Swim::Rhi::TextureUsage::Storage;
			desc.Extent = { view.Width, view.Height, 1 };
			desc.DebugName = "Transition hold";
			slots[0] = device->CreateTexture(desc);
			slots[1] = device->CreateTexture(desc);
			desc.PixelFormat = Swim::Rhi::Format::R32Float;
			desc.DebugName = "Transition hold depth";
			depthSlots[0] = device->CreateTexture(desc);
			depthSlots[1] = device->CreateTexture(desc);
			depthWritten = { false, false };
			slotWidth = view.Width;
			slotHeight = view.Height;
			held = { false, false };
			written = { false, false };
		}

		// Depth transitions read the From picture's view distance (a "FromDepth" binding).
		const std::string_view program = Settings.Program.empty() ? std::string_view(PlacementProgram) : std::string_view(Settings.Program);
		const auto* loaded = !Settings.Program.empty() && context.GetServices().LoadCompute ? &context.GetServices().LoadCompute(program) : nullptr;
		const bool wantsDepth = loaded &&
			std::any_of(loaded->Bindings.begin(), loaded->Bindings.end(),
				[](const RuntimeBinding& b)
				{
					return b.Name == "FromDepth";
				});

		// Each slot (and its depth) is imported at most once per graph.
		std::array<std::optional<Swim::Render::GraphTexture>, 2> importedDepth;
		std::array<std::optional<Swim::Render::GraphTexture>, 2> imported;
		const auto slot = [&](std::size_t i)
		{
			if (!imported[i])
			{
				imported[i] =
					graph.ImportTexture(*slots[i], written[i] ? Swim::Rhi::ResourceState::ShaderRead : Swim::Rhi::ResourceState::Undefined);
				graph.Export(*imported[i], Swim::Rhi::ResourceState::ShaderRead);
			}

			return *imported[i];
		};

		if (capture && slots[0])
		{
			const auto i = static_cast<std::size_t>(Settings.Capture);
			graph.OnAbandoned(
				[this, h = held, w = written, d = depthWritten]
				{
					held = h;
					written = w;
					depthWritten = d;
				});
			CaptureConstants constants{ { view.Width, view.Height, 0, 0 } };
			context.Compute("TransitionCapture")
				.Texture("Color", live)
				.Storage("Output", slot(i))
				.Constants(constants)
				.Dispatch(view.Width, view.Height);
			held[i] = true;
			written[i] = true;

			// Its view distance too, when the transition set to play reads it (FromDepth).
			depthWritten[i] = false;

			if (depthSlots[i] && wantsDepth)
			{
				const auto depth = graph.ImportTexture(
					*depthSlots[i], depthWritten[i] ? Swim::Rhi::ResourceState::ShaderRead : Swim::Rhi::ResourceState::Undefined);
				importedDepth[i] = depth;
				DepthConstants d{ { view.Width, view.Height, 0, 0 }, { view.Projection[11], 0.0f, 0.0f, 0.0f } };
				context.Compute("TransitionDepth").Texture("Depth", context.Depth()).Storage("Output", depth).Constants(d).Dispatch(view.Width, view.Height);
				graph.Export(depth, Swim::Rhi::ResourceState::ShaderRead);
				depthWritten[i] = true;
			}
		}

		if (!Active())
		{
			return;
		}

		const auto picture = [&](const Picture& p) -> Swim::Render::GraphTexture
		{
			switch (p.From)
			{
			case Source::Held0:
			case Source::Held1:
			{
				const auto i = p.From == Source::Held0 ? 0u : 1u;
				return IsHeld(static_cast<int>(i)) ? slot(i) : live;
			}
			case Source::External:
			{
				if (!p.Texture)
				{
					return live;
				}

				const auto texture = graph.ImportTexture(*p.Texture, Swim::Rhi::ResourceState::ShaderRead);
				graph.Export(texture, Swim::Rhi::ResourceState::ShaderRead);
				return texture;
			}
			case Source::Live:
				break;
			}

			return live;
		};

		const auto from = picture(Settings.From);
		const auto to = Settings.Program.empty() ? from : picture(Settings.To);
		TransitionParams params{};
		params.Size[0] = view.Width;
		params.Size[1] = view.Height;
		params.Size[2] = view.Frame;
		params.Info[0] = Settings.Program.empty() ? 0.0f : std::clamp(Finite(Settings.Progress, 0.0f), 0.0f, 1.0f);
		params.Info[1] = std::clamp(Finite(Settings.LinearProgress, 0.0f), 0.0f, 1.0f);
		params.Info[2] = Finite(Settings.Seconds, 0.0f);
		params.Info[3] = float(view.Width) / float(view.Height);

		for (std::size_t i = 0; i < Settings.Params.size(); ++i)
		{
			params.Params[i] = Finite(Settings.Params[i], 0.0f);
		}

		const auto fromPlace = PlacementConstants(Settings.From.Place, float(view.Width), float(view.Height));
		const auto toPlace = PlacementConstants(Settings.To.Place, float(view.Width), float(view.Height));
		std::memcpy(params.From, fromPlace.data(), sizeof(params.From));
		std::memcpy(params.To, toPlace.data(), sizeof(params.To));
		const auto buffer =
			graph.CreateUpload(std::as_bytes(std::span(&params, 1)), "Transition params", Swim::Rhi::BufferUsage::Storage, 16);
		const auto output = context.CreateColorTarget("Screen transition");
		auto pass = context.Compute(program);

		if (wantsDepth)
		{
			const auto& f = Settings.From;
			const bool heldSlot = (f.From == Source::Held0 || f.From == Source::Held1) && IsHeld(f.From == Source::Held0 ? 0 : 1);
			const auto i = f.From == Source::Held1 ? 1u : 0u;
			std::optional<Swim::Render::GraphTexture> fromDepth;

			if (heldSlot && depthSlots[i] && depthWritten[i])
			{
				if (!importedDepth[i])
				{
					importedDepth[i] = graph.ImportTexture(*depthSlots[i], Swim::Rhi::ResourceState::ShaderRead);
					graph.Export(*importedDepth[i], Swim::Rhi::ResourceState::ShaderRead);
				}

				fromDepth = importedDepth[i];
			}
			else if (f.From == Source::External && f.Depth)
			{
				fromDepth = graph.ImportTexture(*f.Depth, Swim::Rhi::ResourceState::ShaderRead);
				graph.Export(*fromDepth, Swim::Rhi::ResourceState::ShaderRead);
			}
			else
			{
				// The live frame's depth (or, for a picture without one, everything far).
				const bool live = f.From == Source::Live || (!heldSlot && f.From != Source::External);
				const auto width = live ? view.Width : 1u;
				const auto height = live ? view.Height : 1u;
				fromDepth = context.CreateTexture(Swim::Rhi::Format::R32Float, width, height, "Transition depth");
				DepthConstants d{ { width, height, live ? 0u : 1u, 0 }, { view.Projection[11], 0.0f, 0.0f, 0.0f } };
				context.Compute("TransitionDepth").Texture("Depth", context.Depth()).Storage("Output", *fromDepth).Constants(d).Dispatch(width, height);
			}

			pass.Texture("FromDepth", *fromDepth);
		}

		pass.Buffer("Constants", buffer)
			.Texture("FromFrame", from)
			.Texture("ToFrame", to)
			.Sampler("LinearClamp")
			.Storage("Output", output)
			.Dispatch(view.Width, view.Height);
		context.SetColor(output);
	}

} // namespace Engine
