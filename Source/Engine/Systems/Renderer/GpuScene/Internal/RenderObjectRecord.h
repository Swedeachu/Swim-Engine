#pragma once
#include <cstdint>

namespace Swim::Render::Internal
{

	// Registry-side state of a live render object; the GPU-visible state lives in
	// the instance/transform mirrors at the handle's row.
	struct RenderObjectRecord
	{
		std::uint64_t TransformFrame = 0; // Frame of the last SetTransform (or creation).
		std::uint64_t CreatedFrame = 0;
		// RenderObjectFlags::Static asked for but held back while the object keeps changing
		// (GpuScene settled casters): it rejoins the static layer at SettleTime.
		bool Unsettled = false;
		std::uint8_t Settles = 0; // Times it rejoined and then changed again.
		double SettleTime = 0.0;  // Seconds on GpuScene's clock.
	};

} // namespace Swim::Render::Internal
