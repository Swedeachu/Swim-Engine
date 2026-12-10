#pragma once

#include "Engine/Systems/Renderer/RHI/RhiContracts.h"

#include <volk.h>

namespace Swim::RhiVulkan
{

	struct VulkanResourceState
	{
		VkPipelineStageFlags2 Stages = VK_PIPELINE_STAGE_2_NONE;
		VkAccessFlags2 Access = VK_ACCESS_2_NONE;
		VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED;
	};

	// shaders narrows the shader states (uniform, shader read and write, sampled depth) to
	// those pipeline stages; All keeps every command.
	VulkanResourceState GetBufferState(
		const Rhi::BufferDesc& desc, Rhi::ResourceState state, Rhi::ShaderStageMask shaders = Rhi::ShaderStageMask::All);
	VulkanResourceState GetTextureState(
		const Rhi::TextureDesc& desc, Rhi::ResourceState state, Rhi::ShaderStageMask shaders = Rhi::ShaderStageMask::All);

} // namespace Swim::RhiVulkan
