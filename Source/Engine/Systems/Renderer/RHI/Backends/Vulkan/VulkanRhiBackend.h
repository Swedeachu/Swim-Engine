#pragma once

#include "Engine/Systems/Renderer/RHI/RhiFactory.h"

#include <string>

namespace Swim::RhiVulkan
{

	std::unique_ptr<Rhi::GraphicsSystem> CreateGraphicsSystem(const Rhi::GraphicsSystemDesc& desc = {});
	bool RegisterGraphicsBackend(Rhi::GraphicsFactory& factory);

	// The global queue priority the last Vulkan device was granted ("high", "normal (...)").
	std::string GetGrantedQueuePriority();

} // namespace Swim::RhiVulkan
