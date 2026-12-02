#include "Engine/Systems/Renderer/Features/MurkSurfaces.h"

#include <algorithm>
#include <cmath>

namespace Engine
{

	namespace
	{

		using Float4 = std::array<float, 4>;

		constexpr float Spacing = 0.8f; // Between vertices. The waves need about two per length.
		constexpr float MaxSide = 256.0f;

		// As in Murk.slang.
		struct Constants
		{
			Float4 Rect;   // From x, z to x, z.
			Float4 Params; // x: height; y: time; z: columns; w: rows.
			Float4 Deep;   // w: amplitude.
			Float4 Silt;   // w: seconds since the frame before.
		};

		static_assert(sizeof(Constants) == 64);

	} // namespace

	RenderGeometryResources MurkSurfaces::PrepareGeometry(RenderFeatureContext& context)
	{
		(void)context;
		step = std::clamp(Time - shownTime, 0.0f, 0.1f);
		shownTime = Time;
		return {};
	}

	void MurkSurfaces::DrawGeometry(RenderFeatureDrawContext& context)
	{
		if (context.Pass() != RenderGeometryPass::Opaque)
		{
			return;
		}

		for (const Pool& pool : Pools)
		{
			const float width = pool.Max[0] - pool.Min[0];
			const float depth = pool.Max[1] - pool.Min[1];

			if (width <= 0.0f || depth <= 0.0f)
			{
				continue;
			}

			const float columns = std::clamp(std::ceil(width / Spacing), 1.0f, MaxSide);
			const float rows = std::clamp(std::ceil(depth / Spacing), 1.0f, MaxSide);
			const Constants constants{ { pool.Min[0], pool.Min[1], pool.Max[0], pool.Max[1] },
				{ pool.Height, shownTime, columns, rows }, { pool.Deep[0], pool.Deep[1], pool.Deep[2], pool.Amplitude },
				{ pool.Silt[0], pool.Silt[1], pool.Silt[2], step } };
			context.Program("MurkSurface")
				.Constants(constants)
				.Draw(static_cast<std::uint32_t>(columns) * static_cast<std::uint32_t>(rows) * 6u);
		}
	}

} // namespace Engine
