#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>

namespace Engine
{

	// A detective's scan of the finished frame: the world sinks to a cold, dark tint; the
	// edges of its geometry (folds and silhouettes, found from the depth's curvature, so flat
	// walls and floors stay quiet however they slope) glow faintly, brighter near the eye;
	// and a pulse of light sweeps out across the world from an origin, lighting the edges
	// and a faint world-space grid as it passes. One full-screen pass after tone mapping;
	// nothing to do while Amount is 0. Pair it with Engine::Outline for what should stand
	// out (drawn after it). Program: ScanVision.
	class ScanVision final : public RenderFeature
	{

	  public:

		struct SettingsData
		{
			float Amount = 0.0f; // 0 off .. 1 full.
			std::array<float, 3> Tint{ 0.12f, 0.32f, 0.42f };	  // The world's cold colour (display-referred).
			std::array<float, 3> EdgeColor{ 0.35f, 0.8f, 1.0f }; // Edge glow.
			float EdgeStrength = 0.55f;
			float EdgeRange = 45.0f; // m: edges fade out with distance.
			std::array<float, 3> Origin{ 0.0f, 0.0f, 0.0f };	   // Where the pulse starts.
			float PulseRadius = -1.0f;							   // m: the front's distance (< 0: no pulse).
			float PulseWidth = 1.5f;							   // m.
			float PulseStrength = 1.0f;
			std::array<float, 3> PulseColor{ 0.45f, 0.9f, 1.0f };
			float GridSpacing = 1.0f; // m between the grid's lines (0: none).
		};

		SettingsData Settings;

		std::string_view GetName() const override { return "ScanVision"; }

		RenderFeatureStage GetStage() const override { return RenderFeatureStage::AfterPostProcess; }

		void Record(RenderFeatureContext& context) override;

	};

} // namespace Engine
