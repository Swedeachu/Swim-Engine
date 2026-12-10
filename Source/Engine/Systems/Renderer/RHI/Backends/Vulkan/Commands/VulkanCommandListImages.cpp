#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Commands/VulkanCommandList.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanFormatUtils.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanResourceAccess.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanResourceState.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanTransferUtils.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Resources/VulkanBuffer.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Resources/VulkanTexture.h"

#include <vector>

namespace Swim::RhiVulkan
{

	void VulkanCommandList::RequireImageQueue() const
	{
		if (poolState->FamilyIndex != GetState()->QueueFamilies.Graphics)
		{
			RequireComputeQueue();
		}
	}

	void VulkanCommandList::Transition(Rhi::Texture& texture, Rhi::ResourceState before, Rhi::ResourceState after,
		const Rhi::TextureSubresourceRange& range)
	{
		RequireRecording(true);
		RequireImageQueue();
		const auto barrier = MakeImageBarrier(texture, before, after, range);
		VkDependencyInfo dependency{};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.imageMemoryBarrierCount = 1;
		dependency.pImageMemoryBarriers = &barrier;
		GetState()->Dispatch.vkCmdPipelineBarrier2(commandBuffer, &dependency);
	}

	void VulkanCommandList::Transitions(std::span<const BufferBarrier> buffers, std::span<const TextureBarrier> textures)
	{
		if (buffers.empty() && textures.empty())
		{
			return;
		}

		RequireRecording(true);

		if (!textures.empty())
		{
			RequireImageQueue();
		}

		// Reused per thread: a frame records hundreds of these.
		thread_local std::vector<VkBufferMemoryBarrier2> bufferBarriers;
		thread_local std::vector<VkImageMemoryBarrier2> imageBarriers;
		bufferBarriers.clear();
		imageBarriers.clear();

		for (const auto& barrier : buffers)
		{
			bufferBarriers.push_back(MakeBufferBarrier(*barrier.Resource, barrier.Before, barrier.After, barrier.BeforeStages, barrier.AfterStages));
		}

		for (const auto& barrier : textures)
		{
			imageBarriers.push_back(
				MakeImageBarrier(*barrier.Resource, barrier.Before, barrier.After, barrier.Range, barrier.BeforeStages, barrier.AfterStages));
		}

		VkDependencyInfo dependency{};
		dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
		dependency.bufferMemoryBarrierCount = static_cast<std::uint32_t>(bufferBarriers.size());
		dependency.pBufferMemoryBarriers = bufferBarriers.data();
		dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(imageBarriers.size());
		dependency.pImageMemoryBarriers = imageBarriers.data();
		GetState()->Dispatch.vkCmdPipelineBarrier2(commandBuffer, &dependency);
	}

	Rhi::ShaderStageMask VulkanCommandList::BarrierStages(Rhi::ShaderStageMask stages) const
	{
		return poolState->FamilyIndex == GetState()->QueueFamilies.Graphics ? stages : Rhi::ShaderStageMask::All;
	}

	VkImageMemoryBarrier2 VulkanCommandList::MakeImageBarrier(Rhi::Texture& texture, Rhi::ResourceState before, Rhi::ResourceState after,
		const Rhi::TextureSubresourceRange& range, Rhi::ShaderStageMask beforeStages, Rhi::ShaderStageMask afterStages) const
	{
		const auto graphicsOnly = Rhi::ResourceState::ColorAttachment | Rhi::ResourceState::DepthStencilRead |
			Rhi::ResourceState::DepthStencilWrite | Rhi::ResourceState::Present;

		if (poolState->FamilyIndex != GetState()->QueueFamilies.Graphics && Rhi::HasAny(before | after, graphicsOnly))
		{
			throw std::invalid_argument("Compute image barriers cannot use attachment or presentation states");
		}

		auto& native = RequireResource<VulkanTexture>(texture, GetState());

		if (after == Rhi::ResourceState::Undefined ||
			((before == Rhi::ResourceState::Present || after == Rhi::ResourceState::Present) && !native.IsSwapchainImage()))
		{
			throw std::invalid_argument("Undefined is source-only; Present requires a swapchain image");
		}

		const auto source = GetTextureState(texture.GetDesc(), before, BarrierStages(beforeStages));
		const auto destination = GetTextureState(texture.GetDesc(), after, BarrierStages(afterStages));
		VkImageMemoryBarrier2 barrier{};
		barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
		barrier.srcStageMask = source.Stages;
		barrier.srcAccessMask = source.Access;
		barrier.dstStageMask = destination.Stages;
		barrier.dstAccessMask = destination.Access;
		barrier.oldLayout = source.Layout;
		barrier.newLayout = destination.Layout;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.image = FromNativeHandle<VkImage>(texture.GetNativeHandle());
		barrier.subresourceRange = GetSubresourceRange(texture.GetDesc(), range);
		return barrier;
	}

	void VulkanCommandList::CopyTexture(Rhi::Texture& source, Rhi::Texture& destination, const Rhi::TextureCopyRegion& region)
	{
		RequireRecording(true);
		RequireImageQueue();
		RequireResource<VulkanTexture>(source, GetState());
		RequireResource<VulkanTexture>(destination, GetState());
		const auto& sourceDesc = source.GetDesc();
		const auto& destinationDesc = destination.GetDesc();

		if (&source == &destination || sourceDesc.PixelFormat != destinationDesc.PixelFormat ||
			sourceDesc.Dimension != destinationDesc.Dimension || sourceDesc.Samples != destinationDesc.Samples ||
			!HasTextureUsage(sourceDesc.Usage, Rhi::TextureUsage::TransferSource) ||
			!HasTextureUsage(destinationDesc.Usage, Rhi::TextureUsage::TransferDestination))
		{
			throw std::invalid_argument("Vulkan image copy requires distinct matching textures with transfer usage");
		}

		// Depth-only images copy their depth aspect (whole-image regions are not required for
		// non-stencil depth); everything else must be an uncompressed colour format.
		const bool depth = Rhi::IsDepthFormat(sourceDesc.PixelFormat) && !Rhi::HasStencil(sourceDesc.PixelFormat);

		if (!depth)
		{
			GetColorTexelBytes(sourceDesc.PixelFormat);
		}

		ValidateCopyExtent(sourceDesc, region.Source, region.SourceOffset, region.Extent);
		ValidateCopyExtent(destinationDesc, region.Destination, region.DestinationOffset, region.Extent);
		const VkImageAspectFlags aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
		VkImageCopy copy{};
		copy.srcSubresource = { aspect, region.Source.MipLevel, region.Source.ArrayLayer, 1 };
		copy.dstSubresource = { aspect, region.Destination.MipLevel, region.Destination.ArrayLayer, 1 };
		copy.srcOffset = { region.SourceOffset.X, region.SourceOffset.Y, region.SourceOffset.Z };
		copy.dstOffset = { region.DestinationOffset.X, region.DestinationOffset.Y, region.DestinationOffset.Z };
		copy.extent = { region.Extent.Width, region.Extent.Height, region.Extent.Depth };
		GetState()->Dispatch.vkCmdCopyImage(commandBuffer, FromNativeHandle<VkImage>(source.GetNativeHandle()),
			VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, FromNativeHandle<VkImage>(destination.GetNativeHandle()),
			VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
	}

	void VulkanCommandList::CopyBufferToTexture(Rhi::Buffer& source, Rhi::Texture& destination, const Rhi::BufferTextureCopyRegion& region)
	{
		RequireRecording(true);
		RequireImageQueue();
		RequireResource<VulkanBuffer>(source, GetState());
		RequireResource<VulkanTexture>(destination, GetState());

		if (!HasBufferUsage(source.GetDesc().Usage, Rhi::BufferUsage::TransferSource) ||
			!HasTextureUsage(destination.GetDesc().Usage, Rhi::TextureUsage::TransferDestination))
		{
			throw std::invalid_argument("Vulkan upload requires transfer source/destination usage");
		}

		const auto copy = GetBufferImageCopy(source.GetDesc(), destination.GetDesc(), region);
		GetState()->Dispatch.vkCmdCopyBufferToImage(commandBuffer, FromNativeHandle<VkBuffer>(source.GetNativeHandle()),
			FromNativeHandle<VkImage>(destination.GetNativeHandle()), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
	}

	void VulkanCommandList::CopyTextureToBuffer(Rhi::Texture& source, Rhi::Buffer& destination, const Rhi::BufferTextureCopyRegion& region)
	{
		RequireRecording(true);
		RequireImageQueue();
		RequireResource<VulkanTexture>(source, GetState());
		RequireResource<VulkanBuffer>(destination, GetState());

		if (!HasTextureUsage(source.GetDesc().Usage, Rhi::TextureUsage::TransferSource) ||
			!HasBufferUsage(destination.GetDesc().Usage, Rhi::BufferUsage::TransferDestination))
		{
			throw std::invalid_argument("Vulkan readback requires transfer source/destination usage");
		}

		const auto copy = GetBufferImageCopy(destination.GetDesc(), source.GetDesc(), region);
		GetState()->Dispatch.vkCmdCopyImageToBuffer(commandBuffer, FromNativeHandle<VkImage>(source.GetNativeHandle()),
			VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, FromNativeHandle<VkBuffer>(destination.GetNativeHandle()), 1, &copy);
	}

} // namespace Swim::RhiVulkan
