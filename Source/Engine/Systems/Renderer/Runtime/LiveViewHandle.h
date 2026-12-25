#pragma once

#include <cstdint>

namespace Engine
{

	// Names one live view (LiveViews.h). Generations are unique in the process, so a handle
	// from before the renderer was rebuilt never names a newer view.
	struct LiveViewHandle
	{
		std::uint32_t Index = UINT32_MAX;
		std::uint32_t Generation = 0;

		bool IsValid() const { return Index != UINT32_MAX; }

		bool operator==(const LiveViewHandle&) const = default;
	};

} // namespace Engine
