#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{

	// Bends what is seen through moving air: round patches that twist the image and draw it
	// in (or push it out) in rings. Set Warps and Time every frame. It reads the copy of the
	// opaque scene, which only the main view has: views through portals show none, and what
	// is transparent does not bend. Program: AirWarp.
	class AirWarps final : public RenderFeature
	{

	  public:

		using Float3 = std::array<float, 3>;

		struct Warp
		{
			Float3 Center{ 0.0f, 0.0f, 0.0f };
			float Radius = 3.0f;
			float Strength = 1.0f; // Below zero: outward.
			float Twist = 1.0f;
			// Above zero: hot air instead, shimmering as it rises. 1 for the haze over an exhaust;
			// Strength is how much and Twist has no say.
			float Heat = 0.0f;
		};

		static constexpr std::size_t MaxWarps = 48;

		std::vector<Warp> Warps; // The first MaxWarps.
		float Time = 0.0f;

		std::string_view GetName() const override { return "Air warps"; }

		std::uint32_t GetGeometryPasses() const override
		{
			return Warps.empty() ? 0u : RenderGeometryPassBit(RenderGeometryPass::Transparent);
		}

		RenderGeometryResources PrepareGeometry(RenderFeatureContext& context) override;

		void DrawGeometry(RenderFeatureDrawContext& context) override;

	  private:

		std::uint32_t count = 0;
		float width = 1.0f;
		float height = 1.0f;
		Swim::Render::GraphBuffer buffer{};

	};

} // namespace Engine
