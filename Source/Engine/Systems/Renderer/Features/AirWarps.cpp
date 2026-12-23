#include "Engine/Systems/Renderer/Features/AirWarps.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace Engine
{

	namespace
	{

		// As in AirWarp.slang.
		struct WarpRecord
		{
			std::array<float, 4> Center; // w: radius.
			std::array<float, 4> Params; // x: strength; y: twist; z: heat.
		};

		struct Constants
		{
			float Width = 1.0f;
			float Height = 1.0f;
			float Time = 0.0f;
			float Reserved = 0.0f;
		};

	} // namespace

	RenderGeometryResources AirWarps::PrepareGeometry(RenderFeatureContext& context)
	{
		count = static_cast<std::uint32_t>(std::min(Warps.size(), MaxWarps));
		width = static_cast<float>(std::max(context.View().Width, 1u));
		height = static_cast<float>(std::max(context.View().Height, 1u));
		RenderGeometryResources resources;

		if (count == 0)
		{
			return resources;
		}

		std::vector<WarpRecord> records;

		for (const Warp& warp : std::span(Warps).first(count))
		{
			records.push_back({ { warp.Center[0], warp.Center[1], warp.Center[2], std::max(warp.Radius, 0.01f) },
				{ warp.Strength, warp.Twist, warp.Heat, 0.0f } });
		}

		buffer = context.Graph().CreateUpload(
			std::as_bytes(std::span(records)), "Air warps", Swim::Rhi::BufferUsage::Storage, 16);
		resources.Buffers = { buffer };
		resources.SceneCopy = true;
		return resources;
	}

	void AirWarps::DrawGeometry(RenderFeatureDrawContext& context)
	{
		const auto color = context.SceneColor();
		const auto depth = context.SceneDepth();

		if (count == 0 || context.Pass() != RenderGeometryPass::Transparent || !color || !depth)
		{
			return;
		}

		const Constants constants{ width, height, std::fmod(Time, 3600.0f), 0.0f };
		context.Program("AirWarp")
			.Buffer("Warps", buffer)
			.Texture("SceneColor", *color)
			.Texture("SceneDepth", *depth)
			.Sampler("SceneSampler", "LinearClamp")
			.Constants(constants)
			.Draw(count * 6u);
	}

} // namespace Engine
