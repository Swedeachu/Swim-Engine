#pragma once

#include "Engine/Systems/Renderer/Features/ScreenLookSettings.h"
#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Engine
{

	struct RenderSettings;

	// The scene's own buffers the looks read, as the frame renderer has them.
	struct ScreenLookInputs
	{
		// R32Float ObjectId + 1 (ForwardPlusTargets::ObjectId) and the GPU scene's instance rows:
		// what the render mask is built from. Without ObjectId no layer is selected (all World);
		// without the rows only feature geometry's layers (RenderMaskObjectId) are.
		std::optional<Swim::Render::GraphTexture> ObjectId;
		std::optional<Swim::Render::GraphBuffer> Instances;
		std::uint32_t InstanceRows = 0;
		// RG16Float motion (current minus previous uv) for the datamosh; without it the old
		// picture holds still.
		std::optional<Swim::Render::GraphTexture> Velocity;
	};

	// Records RenderSettings::Looks (ScreenLookSettings) on the display-referred frame, plus
	// RenderSettings::Effects.Glow (the edit's deep glow) as a deep glow. Owned by the frame
	// renderer; the context's Color() is the frame (RGBA8, sRGB encoded) and its Depth() the
	// scene depth. In order, each only when it is on:
	//   render mask (when an effect selects layers) -> glow, halation and film bloom chains
	//   (half size down to 1/256) and god rays (half size) -> one composite with the trails
	//   -> pixel sort -> datamosh -> lens and curves.
	// Cost at 1080p: each chain is about 17 small dispatches, the largest at half size; the
	// composite and finish are one full-size pass each; pixel sorting is the heavy one (up to
	// about 112 taps per pixel inside a run) and is meant for short beat-drop moments.
	class ScreenLooks
	{

	  public:

		// Whether anything would be recorded with these settings.
		static bool Active(const RenderSettings& settings);

		// Records the looks; the frame ends up in context.Color().
		void Record(RenderFeatureContext& context, const ScreenLookInputs& inputs);

		// The render mask (RenderMask.h): R32Uint, each texel its RenderMaskLayer. Empty
		// without the object id target and the GPU scene rows.
		static std::optional<Swim::Render::GraphTexture> RecordMask(RenderFeatureContext& context, const ScreenLookInputs& inputs);

		// Forgets the datamosh history (a cut).
		void ResetHistory() { historyValid = false; }

		// The CPU projection of the trails into the segments LookComposite draws: per segment
		// pixel endpoints, reverse-Z depths, core and halo widths and colour. Segments behind
		// the camera are dropped; at most maxSegments.
		struct TrailSegment
		{
			std::array<float, 4> Points{};
			std::array<float, 4> Shape{};
			std::array<float, 4> Color{};
		};

		static std::vector<TrailSegment> ProjectTrails(
			const std::vector<ScreenLookSettings::Trail>& trails, const RenderFeatureView& view, std::size_t maxSegments = 1024);

		// The per-scale weights of a glow chain of `levels` scales (sum 1): deep glows move the
		// weight to the wide scales as the radius grows; simple glows spread it evenly.
		static std::vector<float> GlowWeights(bool deep, float radius, std::uint32_t levels);

	  private:

		std::unique_ptr<Swim::Rhi::Texture> history;
		std::uint32_t historyWidth = 0;
		std::uint32_t historyHeight = 0;
		bool historyValid = false;
		bool historyWritten = false;
		std::uint32_t lastMoshFrame = 0;

	};

} // namespace Engine
