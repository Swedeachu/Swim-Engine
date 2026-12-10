#pragma once
#include <chrono>
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphResource.h"

namespace Swim::Render::Internal
{

	struct GraphPooledResource
	{
		GraphResource Description;
		std::unique_ptr<Rhi::RhiObject> Object;
		std::uint64_t LastUsed = 0; // Execution that last bound it (orders spares, newest first).
		std::chrono::steady_clock::time_point LastUsedAt{}; // Spares age out from this.
		bool Reserved = false; // Created by Reserve: kept (within the count limit) until first used.
	};

} // namespace Swim::Render::Internal
