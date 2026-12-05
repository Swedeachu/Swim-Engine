#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"
#include "Engine/Systems/Renderer/Temporal/MotionBlurSettings.h"

#include <cstdint>
#include <memory>

namespace Engine
{

	struct RenderSettings;

	// The tile grid of one frame: tiles as wide as the longest half-streak, so the 3x3
	// neighbourhood of a pixel's tile holds every streak that reaches it.
	struct MotionBlurTiling
	{
		float MaxRadius = 0.0f; // Pixels: half of MaxBlur scaled with the frame height.
		std::uint32_t TileSize = 0;
		std::uint32_t TilesX = 0;
		std::uint32_t TilesY = 0;
	};

	MotionBlurTiling GetMotionBlurTiling(const Swim::Render::MotionBlurSettings& settings, std::uint32_t width, std::uint32_t height);

	// RenderSettings::MotionBlur over color (linear HDR after TAA; depth and the RG16Float
	// velocity target of the same frame). Five compute passes (MotionBlur.slang); returns color
	// unchanged when the blur is off, on a camera cut, or the view is empty.
	Swim::Render::GraphTexture RecordMotionBlur(Swim::Render::RenderGraph& graph, const RenderFeatureView& view,
		const RenderSettings& settings, Swim::Render::GraphTexture color, Swim::Render::GraphTexture depth,
		Swim::Render::GraphTexture velocity, RenderFeatureContext::Services services);

	// RenderSettings::Subframes: sums frames into a persistent RGBA32Float texture and returns
	// their running average (color itself when off).
	class SubframeAccumulator
	{

	  public:
		Swim::Render::GraphTexture Record(Swim::Render::RenderGraph& graph, const RenderFeatureView& view, const RenderSettings& settings,
			Swim::Render::GraphTexture color, RenderFeatureContext::Services services);

	  private:
		std::unique_ptr<Swim::Rhi::Texture> sum;
		bool written = false;
		std::unique_ptr<Swim::Rhi::Texture> retired; // Replaced by a resize; kept until frames in flight are done.
		std::uint32_t retiredFrames = 0;
	};

} // namespace Engine
