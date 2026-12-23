#pragma once

#include "Engine/Platform/Internal/VulkanWsi.h"
#include "Engine/Platform/Window.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Commands/VulkanCommandPool.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Commands/VulkanCommandPoolState.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanDeviceState.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanMemoryBudget.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanFormatUtils.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanStorageTexture.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanDepthSampling.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanTextureViews.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanNativeHandle.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Resources/VulkanBuffer.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Resources/VulkanTexture.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Resources/VulkanTextureView.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Sync/VulkanFence.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Sync/VulkanSemaphore.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Sync/VulkanTimeline.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanQueue.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanRayTracing.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanSwapchain.h"
#include "Engine/Systems/Renderer/RHI/RhiContracts.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Pipelines/VulkanGraphicsPipeline.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Pipelines/VulkanComputePipeline.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Resources/VulkanSampler.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Descriptors/VulkanDescriptorTable.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Queries/VulkanQueryPool.h"

#include <array>
#include <vk_mem_alloc.h>
#include <volk.h>

#include <cstdint>
#include <memory>
#include <string>

namespace Swim::RhiVulkan
{

	// With a compute queue family of its own (async compute), buffers and images are shared by
	// both families: either queue may use them in turn, ordered by the render graph's timeline
	// waits, with no ownership transfers. On one family they stay exclusive.
	template <typename CreateInfo> void ShareAcrossQueues(CreateInfo& info, const std::array<std::uint32_t, 2>& families)
	{
		if (families[0] != families[1] && families[1] != UINT32_MAX)
		{
			info.sharingMode = VK_SHARING_MODE_CONCURRENT;
			info.queueFamilyIndexCount = 2;
			info.pQueueFamilyIndices = families.data();
		}
		else
		{
			info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		}
	}


	class VulkanDevice final : public Rhi::Device
	{

	  public:

		VulkanDevice(std::shared_ptr<VulkanDeviceState> state, Rhi::AdapterInfo adapterInfo, std::unique_ptr<VulkanQueue> graphicsQueue,
			std::unique_ptr<VulkanQueue> computeQueue, std::unique_ptr<VulkanQueue> transferQueue)
			: state(std::move(state)), adapterInfo(std::move(adapterInfo)), graphicsQueue(std::move(graphicsQueue)),
			  computeQueue(std::move(computeQueue)), transferQueue(std::move(transferQueue))
		{
			this->adapterInfo.Capabilities.RayQuery = this->state->RayQueryEnabled;

			if (this->state->RayQueryEnabled)
			{
				rayTracing = std::make_unique<VulkanRayTracing>(this->state, [this](const Rhi::BufferDesc& desc) { return CreateBuffer(desc); });
			}
		}

		Rhi::RayTracingDevice* GetRayTracing() override { return rayTracing.get(); }

		std::uintptr_t GetNativeHandle() const override { return ToNativeHandle(state->Device.device); }

		const Rhi::AdapterInfo& GetAdapterInfo() const override { return adapterInfo; }

		std::shared_ptr<Rhi::DeviceDiagnostics> GetDeviceDiagnostics() const override { return state->Diagnostics; }

		Rhi::MemoryBudgetSnapshot GetMemoryBudgetSnapshot() const override { return QueryVulkanMemoryBudget(*state); }

		Rhi::PipelineCacheLoadStatus LoadPipelineCache(std::span<const std::byte> data) override
		{
			return LoadVulkanPipelineCache(*state, data);
		}

		Rhi::PipelineCacheData GetPipelineCacheData() const override { return ExportVulkanPipelineCache(*state); }

		Rhi::Queue& GetQueue(Rhi::QueueType type) override
		{
			switch (type)
			{
			case Rhi::QueueType::Graphics:
				return *graphicsQueue;
			case Rhi::QueueType::Compute:
				return *computeQueue;
			case Rhi::QueueType::Transfer:
				return *transferQueue;
			}

			return *graphicsQueue;
		}

		Rhi::SwapchainSupport QuerySwapchainSupport(Platform::Window& window) const override;

		std::unique_ptr<Rhi::Swapchain> CreateSwapchain(Platform::Window& window, const Rhi::SwapchainDesc& desc) override;

		std::unique_ptr<Rhi::Buffer> CreateBuffer(const Rhi::BufferDesc& desc) override
		{
			RequireVulkanDevice(*state);

			if (desc.Size == 0 || desc.Usage == Rhi::BufferUsage::None ||
				(desc.PersistentMap &&
					((desc.Memory != Rhi::MemoryPreference::CpuToGpu && desc.Memory != Rhi::MemoryPreference::GpuToCpu) ||
						desc.Size > std::numeric_limits<std::size_t>::max())))
			{
				return nullptr;
			}

			const VkBufferUsageFlags usage = ToVkBufferUsage(desc.Usage);

			if (usage == 0)
			{
				return nullptr;
			}

			VkBufferCreateInfo createInfo{};
			createInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
			createInfo.size = desc.Size;
			createInfo.usage = usage;
			const std::array<std::uint32_t, 2> families{ state->QueueFamilies.Graphics, state->QueueFamilies.Compute };
			ShareAcrossQueues(createInfo, families);

			VmaAllocationCreateInfo allocationInfo{};

			switch (desc.Memory)
			{
			case Rhi::MemoryPreference::DeviceLocal:
				allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
				break;
			case Rhi::MemoryPreference::CpuToGpu:
				allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
				allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
				break;
			case Rhi::MemoryPreference::GpuToCpu:
				allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
				allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
				break;
			default:
				return nullptr;
			}

			if (desc.PersistentMap)
			{
				allocationInfo.flags |= VMA_ALLOCATION_CREATE_MAPPED_BIT;
			}

			VmaAllocationInfo mappedInfo{};
			VkBuffer buffer = VK_NULL_HANDLE;
			VmaAllocation allocation = nullptr;

			if (CheckVulkanResult(*state,
					vmaCreateBuffer(state->Allocator, &createInfo, &allocationInfo, &buffer, &allocation, &mappedInfo),
					"vmaCreateBuffer") != VK_SUCCESS)
			{
				return nullptr;
			}

			if (desc.PersistentMap && mappedInfo.pMappedData == nullptr)
			{
				vmaDestroyBuffer(state->Allocator, buffer, allocation);
				return nullptr;
			}

			try
			{
				if (!desc.DebugName.empty())
				{
					const std::string debugName(desc.DebugName);
					vmaSetAllocationName(state->Allocator, allocation, debugName.c_str());
				}

				RequireVulkanDevice(*state);
				return std::make_unique<VulkanBuffer>(
					state, buffer, allocation, desc, desc.PersistentMap ? mappedInfo.pMappedData : nullptr);
			}
			catch (...)
			{
				vmaDestroyBuffer(state->Allocator, buffer, allocation);
				throw;
			}
		}

		std::unique_ptr<Rhi::Texture> CreateTexture(const Rhi::TextureDesc& desc) override
		{
			RequireVulkanDevice(*state);

			if (!ValidateTextureDesc(desc) || !ValidateVulkanStorageTexture(*state, desc) ||
				!ValidateVulkanSampledDepthTexture(*state, desc) ||
				desc.ArrayLayers > state->Device.physical_device.properties.limits.maxImageArrayLayers)
			{
				return nullptr;
			}

			VkImageCreateInfo createInfo{};
			createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
			createInfo.flags = desc.Dimension == Rhi::TextureDimension::TextureCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
			createInfo.imageType = ToVkImageType(desc.Dimension);
			createInfo.format = ToVkFormat(desc.PixelFormat);
			createInfo.extent = { desc.Extent.Width, desc.Extent.Height, desc.Extent.Depth };
			createInfo.mipLevels = desc.MipLevels;
			createInfo.arrayLayers = desc.ArrayLayers;
			createInfo.samples = ToVkSampleCount(desc.Samples);
			createInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
			createInfo.usage = ToVkImageUsage(desc.Usage);
			const std::array<std::uint32_t, 2> families{ state->QueueFamilies.Graphics, state->QueueFamilies.Compute };
			ShareAcrossQueues(createInfo, families);
			createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

			if (createInfo.usage == 0)
			{
				return nullptr;
			}

			VmaAllocationCreateInfo allocationInfo{};
			allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

			VkImage image = VK_NULL_HANDLE;
			VmaAllocation allocation = nullptr;

			if (CheckVulkanResult(*state, vmaCreateImage(state->Allocator, &createInfo, &allocationInfo, &image, &allocation, nullptr),
					"vmaCreateImage") != VK_SUCCESS)
			{
				return nullptr;
			}

			if (!desc.DebugName.empty())
			{
				const std::string debugName(desc.DebugName);
				vmaSetAllocationName(state->Allocator, allocation, debugName.c_str());
			}

			return std::make_unique<VulkanTexture>(state, image, desc, allocation);
		}

		std::unique_ptr<Rhi::TextureView> CreateTextureView(Rhi::Texture& texture, const Rhi::TextureViewDesc& desc) override
		{
			RequireVulkanDevice(*state);
			auto* vulkanTexture = dynamic_cast<VulkanTexture*>(&texture);

			if (vulkanTexture == nullptr || vulkanTexture->GetState().get() != state.get())
			{
				return nullptr;
			}

			const Rhi::TextureDesc& textureDesc = vulkanTexture->GetDesc();
			const Rhi::Format viewFormat = desc.PixelFormat == Rhi::Format::Undefined ? textureDesc.PixelFormat : desc.PixelFormat;

			if (!ValidateVulkanTextureView(textureDesc, desc, state->Device.physical_device.features.imageCubeArray != VK_FALSE))
			{
				return nullptr;
			}

			VkImageViewCreateInfo createInfo{};
			createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
			createInfo.image = FromNativeHandle<VkImage>(vulkanTexture->GetNativeHandle());
			createInfo.viewType = ToVkImageViewType(desc.Dimension);
			createInfo.format = ToVkFormat(viewFormat);
			createInfo.subresourceRange.aspectMask = GetVulkanTextureViewAspect(viewFormat, desc.Aspect);
			createInfo.subresourceRange.baseMipLevel = desc.BaseMipLevel;
			createInfo.subresourceRange.levelCount = desc.MipLevelCount;
			createInfo.subresourceRange.baseArrayLayer = desc.BaseArrayLayer;
			createInfo.subresourceRange.layerCount = desc.ArrayLayerCount;

			// Cached on the texture: the view objects handed out do not own the VkImageView.
			const VulkanTexture::ViewKey key{ static_cast<std::uint32_t>(createInfo.viewType), static_cast<std::uint32_t>(createInfo.format),
				createInfo.subresourceRange.aspectMask, desc.BaseMipLevel, desc.MipLevelCount, desc.BaseArrayLayer, desc.ArrayLayerCount };
			const VkImageView view = vulkanTexture->GetOrCreateView(key,
				[&]
				{
					VkImageView created = VK_NULL_HANDLE;

					if (CheckVulkanResult(*state, state->Dispatch.vkCreateImageView(state->Device.device, &createInfo, nullptr, &created),
							"vkCreateImageView") != VK_SUCCESS)
					{
						return VkImageView(VK_NULL_HANDLE);
					}

					return created;
				});

			if (view == VK_NULL_HANDLE)
			{
				return nullptr;
			}

			Rhi::TextureViewDesc resolvedDesc = desc;
			resolvedDesc.PixelFormat = viewFormat;
			return std::make_unique<VulkanTextureView>(state, *vulkanTexture, view, resolvedDesc, false);
		}

		std::unique_ptr<Rhi::Sampler> CreateSampler(const Rhi::SamplerDesc& desc) override
		{
			RequireVulkanDevice(*state);
			return VulkanSampler::Create(state, desc);
		}

		std::unique_ptr<Rhi::ShaderProgram> CreateShaderProgram(const Rhi::ShaderProgramDesc& desc) override
		{
			RequireVulkanDevice(*state);
			return VulkanShaderProgram::Create(state, desc);
		}

		std::unique_ptr<Rhi::PipelineLayout> CreatePipelineLayout(const Rhi::PipelineLayoutDesc& desc) override
		{
			RequireVulkanDevice(*state);
			return VulkanPipelineLayout::Create(state, desc);
		}

		std::unique_ptr<Rhi::GraphicsPipeline> CreateGraphicsPipeline(const Rhi::GraphicsPipelineDesc& desc) override
		{
			RequireVulkanDevice(*state);
			return VulkanGraphicsPipeline::Create(state, desc);
		}

		std::unique_ptr<Rhi::ComputePipeline> CreateComputePipeline(const Rhi::ComputePipelineDesc& desc) override
		{
			RequireVulkanDevice(*state);
			return VulkanComputePipeline::Create(state, desc);
		}

		std::unique_ptr<Rhi::DescriptorTable> CreateDescriptorTable(const Rhi::DescriptorTableDesc& desc) override
		{
			RequireVulkanDevice(*state);
			return VulkanDescriptorTable::Create(state, desc);
		}

		std::unique_ptr<Rhi::CommandPool> CreateCommandPool(Rhi::QueueType queueType) override
		{
			RequireVulkanDevice(*state);
			std::uint32_t familyIndex = UINT32_MAX;

			switch (queueType)
			{
			case Rhi::QueueType::Graphics:
				familyIndex = state->QueueFamilies.Graphics;
				break;
			case Rhi::QueueType::Compute:
				familyIndex = state->QueueFamilies.Compute;
				break;
			case Rhi::QueueType::Transfer:
				familyIndex = state->QueueFamilies.Transfer;
				break;
			}

			if (familyIndex == UINT32_MAX)
			{
				return nullptr;
			}

			VkCommandPoolCreateInfo createInfo{};
			createInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
			createInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
			createInfo.queueFamilyIndex = familyIndex;

			VkCommandPool commandPool = VK_NULL_HANDLE;

			if (CheckVulkanResult(*state, state->Dispatch.vkCreateCommandPool(state->Device.device, &createInfo, nullptr, &commandPool),
					"vkCreateCommandPool") != VK_SUCCESS)
			{
				return nullptr;
			}

			auto poolState = std::make_shared<VulkanCommandPoolState>();
			poolState->DeviceState = state;
			poolState->Pool = commandPool;
			poolState->FamilyIndex = familyIndex;
			return std::make_unique<VulkanCommandPool>(std::move(poolState));
		}

		std::unique_ptr<Rhi::Semaphore> CreateGpuSemaphore() override
		{
			RequireVulkanDevice(*state);
			VkSemaphoreCreateInfo createInfo{};
			createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

			VkSemaphore semaphore = VK_NULL_HANDLE;

			if (CheckVulkanResult(*state, state->Dispatch.vkCreateSemaphore(state->Device.device, &createInfo, nullptr, &semaphore),
					"vkCreateSemaphore") != VK_SUCCESS)
			{
				return nullptr;
			}

			SetVulkanObjectName(*state, VK_OBJECT_TYPE_SEMAPHORE, ToNativeHandle(semaphore), "Swim binary semaphore");
			return std::make_unique<VulkanSemaphore>(state, semaphore);
		}

		std::unique_ptr<Rhi::Fence> CreateFence(bool signaled) override
		{
			RequireVulkanDevice(*state);
			VkFenceCreateInfo createInfo{};
			createInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
			createInfo.flags = signaled ? VK_FENCE_CREATE_SIGNALED_BIT : 0;

			VkFence fence = VK_NULL_HANDLE;

			if (CheckVulkanResult(*state, state->Dispatch.vkCreateFence(state->Device.device, &createInfo, nullptr, &fence),
					"vkCreateFence") != VK_SUCCESS)
			{
				return nullptr;
			}

			SetVulkanObjectName(*state, VK_OBJECT_TYPE_FENCE, ToNativeHandle(fence), "Swim fence");
			return std::make_unique<VulkanFence>(state, fence);
		}

		std::unique_ptr<Rhi::Timeline> CreateTimeline(std::uint64_t initialValue) override
		{
			RequireVulkanDevice(*state);
			VkSemaphoreTypeCreateInfo typeInfo{};
			typeInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
			typeInfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
			typeInfo.initialValue = initialValue;

			VkSemaphoreCreateInfo createInfo{};
			createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
			createInfo.pNext = &typeInfo;

			VkSemaphore semaphore = VK_NULL_HANDLE;

			if (CheckVulkanResult(*state, state->Dispatch.vkCreateSemaphore(state->Device.device, &createInfo, nullptr, &semaphore),
					"vkCreateSemaphore") != VK_SUCCESS)
			{
				return nullptr;
			}

			auto timelineState = std::make_shared<VulkanTimelineState>();
			timelineState->DeviceState = state;
			timelineState->Semaphore = semaphore;
			SetVulkanObjectName(*state, VK_OBJECT_TYPE_SEMAPHORE, ToNativeHandle(semaphore), "Swim timeline");
			return std::make_unique<VulkanTimeline>(std::move(timelineState));
		}

		std::unique_ptr<Rhi::QueryPool> CreateQueryPool(const Rhi::QueryPoolDesc& desc) override
		{
			RequireVulkanDevice(*state);
			return VulkanQueryPool::Create(state, desc);
		}

		void WaitIdle() override { WaitForVulkanDeviceIdle(*state); }

		// Idle first: the real device lives on, and nothing may be destroyed while it is in use.
		bool SimulateLoss() override
		{
			WaitIdle();
			state->Diagnostics->TryRecordLoss("SimulateLoss", VK_ERROR_DEVICE_LOST);
			state->Diagnostics->CompleteFaultCapture({});
			return true;
		}

		std::uint64_t GetPipelineLayoutGeneration() const override { return state->PipelineLayoutGeneration.load(std::memory_order_relaxed); }

		bool SetSubmissionThread(bool enabled) override
		{
			if (enabled && !state->SubmitWorker)
			{
				state->SubmitWorker = std::make_unique<VulkanSubmissionWorker>();
			}
			else if (!enabled && state->SubmitWorker)
			{
				state->SubmitWorker->Drain();
				state->SubmitWorker.reset();
			}

			return true;
		}

		Rhi::Upscaler* GetUpscaler() override { return streamline.get(); }

		void SetStreamline(std::unique_ptr<RhiStreamline::Device> value)
		{
			streamline = std::move(value);
			state->Streamline = streamline.get();
		}

		~VulkanDevice() override
		{
			// Streamline's resources go while the device can still wait for them.
			if (streamline)
			{
				try
				{
					WaitIdle();
				}
				catch (...)
				{
				}

				state->Streamline = nullptr;
				streamline.reset();
			}

			// Queued submissions reference the queues this object owns.
			if (state->SubmitWorker)
			{
				try
				{
					state->SubmitWorker->Drain();
				}
				catch (...)
				{
				}

				state->SubmitWorker.reset();
			}
		}

	  private:

		std::shared_ptr<VulkanDeviceState> state;
		Rhi::AdapterInfo adapterInfo;
		std::unique_ptr<VulkanQueue> graphicsQueue;
		std::unique_ptr<VulkanQueue> computeQueue;
		std::unique_ptr<VulkanQueue> transferQueue;
		std::unique_ptr<RhiStreamline::Device> streamline;
		std::unique_ptr<VulkanRayTracing> rayTracing;

	};

} // namespace Swim::RhiVulkan
