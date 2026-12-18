#pragma once

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Pipelines/VulkanPipelineLayout.h"

#include <atomic>
#include <vector>

namespace Swim::RhiVulkan
{

	class VulkanDescriptorTable final : public Rhi::DescriptorTable
	{

	public:

		VulkanDescriptorTable(VulkanPipelineLayout& layout, std::uint32_t space);

		~VulkanDescriptorTable() override;

		static std::unique_ptr<VulkanDescriptorTable> Create(std::shared_ptr<VulkanDeviceState> state, const Rhi::DescriptorTableDesc& desc);

		std::uintptr_t GetNativeHandle() const override;

		Rhi::PipelineLayout& GetLayout() const override;

		std::uint32_t GetSpace() const override;

		void WriteDescriptors(std::span<const Rhi::DescriptorWrite> writes) override;

		bool ReopenForWrites() override
		{
			sealed.store(false);
			return true;
		}

		const std::shared_ptr<VulkanDeviceState>& GetState() const;

		const std::shared_ptr<VulkanPipelineLayoutState>& GetLayoutState() const;

		bool IsComplete() const;

		void Seal();

	private:

		VulkanPipelineLayout& layout;
		std::shared_ptr<VulkanPipelineLayoutState> layoutState;
		std::uint32_t space;
		VkDescriptorPool pool = VK_NULL_HANDLE;
		std::vector<std::uint32_t> poolSignature; // FreeDescriptorPools key.
		VkDescriptorSet set = VK_NULL_HANDLE;
		std::vector<std::vector<bool>> initialized;
		mutable bool complete = false; // Every required element was written (never unwritten after).
		std::atomic<bool> sealed{ false };

	};

} // namespace Swim::RhiVulkan
