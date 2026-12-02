#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{

	// Thick, muddy water with rolling waves: one flat rectangle each, lit in the opaque pass
	// and also drawn in the views through portals. Nothing under it shows. Set Pools and Time
	// every frame. WaveWater is the clear, refracting kind. Program: MurkSurface.
	class MurkSurfaces final : public RenderFeature
	{

	  public:

		using Float3 = std::array<float, 3>;

		struct Pool
		{
			std::array<float, 2> Min{}; // x and z.
			std::array<float, 2> Max{};
			float Height = 0.0f;
			float Amplitude = 1.0f; // Of waves that reach about 0.25 m up at 1.
			Float3 Deep{ 0.05f, 0.031f, 0.013f };
			Float3 Silt{ 0.13f, 0.086f, 0.038f };
		};

		std::vector<Pool> Pools;
		float Time = 0.0f;

		std::string_view GetName() const override { return "Murky water"; }

		std::uint32_t GetGeometryPasses() const override
		{
			return Pools.empty() ? 0u : RenderGeometryPassBit(RenderGeometryPass::Opaque);
		}

		bool DrawsInPortals() const override { return true; }

		RenderGeometryResources PrepareGeometry(RenderFeatureContext& context) override;

		void DrawGeometry(RenderFeatureDrawContext& context) override;

	  private:

		float shownTime = 0.0f;
		float step = 0.0f; // Since the frame before.

	};

} // namespace Engine
