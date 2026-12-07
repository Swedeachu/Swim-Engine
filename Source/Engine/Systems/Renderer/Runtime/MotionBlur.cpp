#include "Engine/Systems/Renderer/Runtime/MotionBlur.h"

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace Engine
{

	namespace
	{

		namespace R = Swim::Render;
		namespace S = Swim::Rhi;

		// MotionBlur.slang's push constants.
		struct MotionBlurConstants
		{
			std::uint32_t Size[2];
			std::uint32_t TileCount[2];
			float Scale;
			float MaxRadius;
			std::uint32_t TileSize;
			std::uint32_t Samples;
			std::uint32_t Mode;
			std::uint32_t Frame;
			float DepthScale;
			float CameraShare; // Mode 2.
		};

		static_assert(sizeof(MotionBlurConstants) == 48);

		struct AccumulateConstants
		{
			std::uint32_t Size[2];
			std::uint32_t Index;
			std::uint32_t Reserved;
		};

		static_assert(sizeof(AccumulateConstants) == 16);

		// MotionBlurView: rows of clip = M * v.
		struct GpuMotionBlurView
		{
			std::array<float, 16> InverseViewProjection;
			std::array<float, 16> PreviousViewProjection;
			std::array<float, 8> InverseProjection; // Rows 2 and 3.
		};

		static_assert(sizeof(GpuMotionBlurView) == 160);

		glm::mat4 FromRows(const std::array<float, 16>& rows)
		{
			glm::mat4 m;

			for (int r = 0; r < 4; ++r)
			{
				for (int c = 0; c < 4; ++c)
				{
					m[c][r] = rows[static_cast<std::size_t>(r * 4 + c)];
				}
			}

			return m;
		}

		std::array<float, 16> ToRows(const glm::mat4& m)
		{
			std::array<float, 16> rows{};

			for (int r = 0; r < 4; ++r)
			{
				for (int c = 0; c < 4; ++c)
				{
					rows[static_cast<std::size_t>(r * 4 + c)] = m[c][r];
				}
			}

			return rows;
		}

		// How far a 10% depth difference already counts fully as in front or behind.
		constexpr float DepthScale = 10.0f;

		// Frames a texture replaced by a resize is kept for (the GPU may still read it).
		constexpr std::uint32_t RetireFrames = 8;

	} // namespace

	MotionBlurTiling GetMotionBlurTiling(const Swim::Render::MotionBlurSettings& settings, std::uint32_t width, std::uint32_t height)
	{
		MotionBlurTiling tiling;
		tiling.MaxRadius = std::max(0.5f * settings.MaxBlur * float(height) / 1080.0f, 1.0f);
		tiling.TileSize = std::max(8u, static_cast<std::uint32_t>(std::ceil(tiling.MaxRadius)));
		tiling.TilesX = (width + tiling.TileSize - 1) / tiling.TileSize;
		tiling.TilesY = (height + tiling.TileSize - 1) / tiling.TileSize;
		return tiling;
	}

	R::GraphTexture RecordMotionBlur(R::RenderGraph& graph, const RenderFeatureView& view, const RenderSettings& settings,
		R::GraphTexture color, R::GraphTexture depth, R::GraphTexture velocity, RenderFeatureContext::Services services)
	{
		const auto& blur = settings.MotionBlur;

		if (!blur.Active() || view.Cut || view.Width == 0 || view.Height == 0)
		{
			return color;
		}

		RenderFeatureContext context(graph, RenderFeatureStage::BeforePostProcess, view, settings, color, depth, std::move(services));
		const MotionBlurTiling tiling = GetMotionBlurTiling(blur, view.Width, view.Height);
		MotionBlurConstants constants{};
		constants.Size[0] = view.Width;
		constants.Size[1] = view.Height;
		constants.TileCount[0] = tiling.TilesX;
		constants.TileCount[1] = tiling.TilesY;
		constants.Scale = 0.5f * blur.Exposure * blur.Strength;
		constants.MaxRadius = tiling.MaxRadius;
		constants.TileSize = tiling.TileSize;
		constants.Samples = std::clamp(blur.Samples + (blur.Samples & 1u), 4u, 32u);
		constants.Mode = blur.Mode == Swim::Render::MotionBlurMode::Camera ? 1u : (blur.Mode == Swim::Render::MotionBlurMode::Objects ? 2u : 0u);
		constants.CameraShare = std::clamp(blur.CameraShare, 0.0f, 1.0f);
		constants.Frame = view.Temporal ? view.Frame : 0u;
		constants.DepthScale = DepthScale;

		const glm::mat4 projection = FromRows(view.Projection);
		const auto inverseProjection = ToRows(glm::inverse(projection));
		GpuMotionBlurView gpuView{};
		gpuView.InverseViewProjection = ToRows(glm::inverse(FromRows(view.ViewProjection)));
		gpuView.PreviousViewProjection = view.PreviousViewProjection;
		std::copy(inverseProjection.begin() + 8, inverseProjection.end(), gpuView.InverseProjection.begin());
		const auto viewBuffer = graph.CreateUpload(
			std::as_bytes(std::span(&gpuView, 1)), "Motion blur view", S::BufferUsage::Storage, 16, sizeof(GpuMotionBlurView));

		const auto packed = context.CreateTexture(S::Format::RGBA16Float, view.Width, view.Height, "Motion blur velocity");
		const auto rows = context.CreateTexture(S::Format::RGBA16Float, tiling.TilesX, view.Height, "Motion blur tile rows");
		const auto tiles = context.CreateTexture(S::Format::RGBA16Float, tiling.TilesX, tiling.TilesY, "Motion blur tiles");
		const auto neighbors = context.CreateTexture(S::Format::RGBA16Float, tiling.TilesX, tiling.TilesY, "Motion blur neighbours");
		const auto output = context.CreateColorTarget("Motion blur");

		context.Compute("MotionBlurPrepare")
			.Texture("Velocity", velocity)
			.Texture("Depth", depth)
			.Buffer("View", viewBuffer)
			.Storage("Packed", packed)
			.Constants(constants)
			.Dispatch(view.Width, view.Height);
		context.Compute("MotionBlurTileRows")
			.Texture("Input", packed)
			.Storage("Output", rows)
			.Constants(constants)
			.Dispatch(tiling.TilesX, view.Height);
		context.Compute("MotionBlurTiles")
			.Texture("Input", rows)
			.Storage("Output", tiles)
			.Constants(constants)
			.Dispatch(tiling.TilesX, tiling.TilesY);
		context.Compute("MotionBlurNeighbors")
			.Texture("Tiles", tiles)
			.Storage("Output", neighbors)
			.Constants(constants)
			.Dispatch(tiling.TilesX, tiling.TilesY);
		context.Compute("MotionBlurGather")
			.Texture("Color", color)
			.Texture("Packed", packed)
			.Texture("Neighbors", neighbors)
			.Storage("Output", output)
			.Constants(constants)
			.Dispatch(view.Width, view.Height);
		return output;
	}

	R::GraphTexture SubframeAccumulator::Record(R::RenderGraph& graph, const RenderFeatureView& view, const RenderSettings& settings,
		R::GraphTexture color, RenderFeatureContext::Services services)
	{
		if (retired && ++retiredFrames > RetireFrames)
		{
			retired.reset();
		}

		const auto& subframes = settings.Subframes;

		if (!subframes.Active() || view.Width == 0 || view.Height == 0 || !services.Device)
		{
			written = false;
			return color;
		}

		if (!sum || sum->GetDesc().Extent.Width != view.Width || sum->GetDesc().Extent.Height != view.Height)
		{
			if (sum)
			{
				retired = std::move(sum);
				retiredFrames = 0;
			}

			S::TextureDesc desc;
			desc.Extent = { view.Width, view.Height, 1 };
			desc.PixelFormat = S::Format::RGBA32Float;
			desc.Usage = S::TextureUsage::Sampled | S::TextureUsage::Storage;
			desc.DebugName = "Sub-frame sum";
			sum = services.Device->CreateTexture(desc);
			written = false;

			if (!sum)
			{
				return color;
			}
		}

		RenderFeatureContext context(graph, RenderFeatureStage::BeforePostProcess, view, settings, color, color, std::move(services));
		const auto target = graph.ImportTexture(*sum, written ? S::ResourceState::ShaderRead : S::ResourceState::Undefined);
		const auto output = context.CreateColorTarget("Sub-frame average");
		AccumulateConstants constants{ { view.Width, view.Height }, written ? subframes.Index : 0u, 0u };
		auto pass = context.Compute("MotionBlurAccumulate");
		pass.Texture("Source", color);
		// Index 0 overwrites the sum, so it is not read (the graph refuses a read of unwritten contents).
		if (constants.Index == 0u)
		{
			pass.Storage("Sum", target);
		}
		else
		{
			pass.ReadWriteStorage("Sum", target);
		}
		pass.Storage("Output", output).Constants(constants).Dispatch(view.Width, view.Height);
		graph.Export(target, S::ResourceState::ShaderRead);
		written = true;
		return output;
	}

} // namespace Engine
