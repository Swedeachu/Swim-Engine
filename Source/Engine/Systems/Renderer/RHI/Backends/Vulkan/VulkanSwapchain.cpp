#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanSwapchain.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanFormatUtils.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanSwapchainColor.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanStreamline.h"

#include <algorithm>
#include <mutex>
#include <stdexcept>

namespace Swim::RhiVulkan
{

	VulkanSwapchain::~VulkanSwapchain()
	{
		if (swapchain.swapchain != VK_NULL_HANDLE && state->PresentationQueue != VK_NULL_HANDLE && !state->Diagnostics->IsLost())
		{
			try
			{
				state->DrainSubmissions();
			}
			catch (...)
			{
			}

			std::scoped_lock lock(*state->PresentationQueueMutex);
			ObserveVulkanResult(*state, state->Dispatch.vkQueueWaitIdle(state->PresentationQueue), "vkQueueWaitIdle (swapchain teardown)");
		}

		DestroySwapchain();

		if (surface != VK_NULL_HANDLE && !DestroyStreamlineSurface(*state->Instance, surface))
		{
			Platform::Internal::DestroyVulkanSurface(
				ToNativeHandle(state->Instance->Instance.instance), ToNativeHandle(surface));
			surface = VK_NULL_HANDLE;
		}
	}

	bool VulkanSwapchain::Initialize()
	{
		const Platform::Extent2D pixelSize = window.GetPixelSize();
		return Rebuild(pixelSize.Width, pixelSize.Height, nullptr);
	}

	Rhi::SwapchainAcquireResult VulkanSwapchain::AcquireNextImage(
		Rhi::Semaphore& signalSemaphore, Rhi::Fence* signalFence)
	{
		const auto size = window.GetPixelSize();

		if (window.IsMinimized() || size.Width == 0 || size.Height == 0)
		{
			session.Suspend();
		}

		return session.Acquire(signalSemaphore, signalFence);
	}

	bool VulkanSwapchain::Present(Rhi::Queue& queue, std::uint32_t imageIndex,
		std::span<Rhi::Semaphore* const> waits)
	{
		return session.Present(queue, imageIndex, waits);
	}

	bool VulkanSwapchain::Resize(Rhi::Extent2D requestedExtent, const Rhi::TimelinePoint& safeAfter)
	{
		if (!Rebuild(requestedExtent.Width, requestedExtent.Height, &safeAfter))
		{
			throw std::runtime_error("Failed to resize Vulkan swapchain; retry Resize before acquiring");
		}

		return !session.IsSuspended();
	}

	bool VulkanSwapchain::Rebuild(std::uint32_t width, std::uint32_t height, const Rhi::TimelinePoint* safeAfter)
	{
		RequireVulkanDevice(*state);
		const auto pixelSize = window.GetPixelSize();

		if (width == 0 || height == 0 || window.IsMinimized() || pixelSize.Width == 0 || pixelSize.Height == 0)
		{
			session.Suspend();
			return true;
		}

		// The native surface can become zero-sized before SDL delivers its event.
		VkSurfaceCapabilitiesKHR capabilities{};
		const auto capabilitiesResult = state->Instance->Dispatch.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
			state->Device.physical_device.physical_device, surface, &capabilities);

		if (capabilitiesResult != VK_SUCCESS)
		{
			session.Invalidate();
			CheckVulkanResult(*state, capabilitiesResult, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
			return false;
		}

		if (capabilities.currentExtent.width == 0 || capabilities.currentExtent.height == 0 ||
			capabilities.maxImageExtent.width == 0 || capabilities.maxImageExtent.height == 0)
		{
			session.Suspend();
			return true;
		}

		session.RequireNoAcquiredImages();
		std::optional<Rhi::SwapchainSurfaceFormat> selected;

		try
		{
			selected = SelectSwapchainFormat(QueryVulkanSwapchainSupport(*state, surface), desc);
		}
		catch (...)
		{
			session.Invalidate();
			throw;
		}

		if (!selected)
		{
			// Selection failed before oldSwapchain retirement. Preserve its images,
			// but require a successful rebuild before the next acquisition.
			session.Invalidate();
			return false;
		}

		bool replaceExisting = swapchain.swapchain != VK_NULL_HANDLE;

		if (replaceExisting && !WaitForRetirement(safeAfter))
		{
			return false;
		}

		// Frame generation is loaded only for a swapchain created while it is: turning it on or
		// off replaces the swapchain outright.
		const bool frameGeneration = state->Streamline && state->Streamline->FrameGenerationWanted();

		if (state->Streamline)
		{
			if (replaceExisting && frameGeneration != builtWithFrameGeneration)
			{
				session.Invalidate();
				DestroySwapchain();
				replaceExisting = false;
			}

			state->Streamline->LoadFrameGeneration(frameGeneration);
			builtWithFrameGeneration = frameGeneration;
		}

		vkb::SwapchainBuilder builder{ state->Device, surface };

		if (replaceExisting)
		{
			builder.set_old_swapchain(swapchain);
		}

		builder
			.set_desired_format(ToVkSurfaceFormat(*selected))
			.set_desired_extent(width, height)
			.set_desired_min_image_count(std::max(2u, desc.ImageCount))
			.set_image_usage_flags(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);

#ifdef VK_EXT_full_screen_exclusive
		// The swapchain never takes the display exclusively: a window filling the screen stays an
		// ordinary window, so focus changes (the Windows key, alt-tab, another window on top) do
		// not hide or minimise it. Exclusive display modes are still set through the window.
		VkSurfaceFullScreenExclusiveInfoEXT windowed{ VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT };
		windowed.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT;

		if (state->Instance->SurfaceCapabilities2Enabled &&
			state->Device.physical_device.is_extension_present(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME))
		{
			builder.add_pNext(&windowed);
		}
#endif

		auto mode = desc.Mode;

		if (mode == Rhi::PresentMode::Auto)
		{
			mode = desc.Vsync ? Rhi::PresentMode::Fifo : Rhi::PresentMode::Mailbox;
		}

		switch (mode)
		{
		case Rhi::PresentMode::Immediate:
			builder
				.set_desired_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR)
				.add_fallback_present_mode(VK_PRESENT_MODE_MAILBOX_KHR)
				.add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR);
			break;
		case Rhi::PresentMode::Mailbox:
			builder
				.set_desired_present_mode(VK_PRESENT_MODE_MAILBOX_KHR)
				.add_fallback_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR)
				.add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR);
			break;
		default:
			builder.set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR);
			break;
		}

		session.Invalidate();
		auto swapchainResult = builder.build();
		// Passing oldSwapchain retires it even if native creation fails. It must
		// never be acquired from, or passed as oldSwapchain on a later retry.
		// Retirement was completed before build, so release it on both paths.
		DestroySwapchain();

		if (!swapchainResult)
		{
			CheckVulkanResult(*state, swapchainResult.vk_result(), "vk-bootstrap swapchain build");
			return false;
		}

		swapchain = std::move(swapchainResult).value();
		// vk-bootstrap may fall back to the first advertised pair when its own
		// second enumeration races a display change. Never expose that mismatch.
		if (!MatchesSwapchainFormat(*selected, swapchain.image_format, swapchain.color_space))
		{
			DestroySwapchain();
			return false;
		}

		SetVulkanObjectName(*state, VK_OBJECT_TYPE_SWAPCHAIN_KHR, ToNativeHandle(swapchain.swapchain), "Swim swapchain");

		try
		{
			auto imagesResult = swapchain.get_images();

			if (!imagesResult)
			{
				DestroySwapchain();
				CheckVulkanResult(*state, imagesResult.vk_result(), "vkGetSwapchainImagesKHR");
				return false;
			}

			auto viewsResult = swapchain.get_image_views();

			if (!viewsResult)
			{
				DestroySwapchain();
				CheckVulkanResult(*state, viewsResult.vk_result(), "vk-bootstrap swapchain image views");
				return false;
			}

			auto newImages = std::move(imagesResult).value();
			imageViews = std::move(viewsResult).value();

			if (newImages.empty() || newImages.size() != imageViews.size())
			{
				DestroySwapchain();
				return false;
			}

			format = selected->PixelFormat;
			colorSpace = selected->ColorSpace;
			extent = { swapchain.extent.width, swapchain.extent.height };
			textures.reserve(newImages.size());
			views.reserve(newImages.size());

			for (std::size_t index = 0; index < newImages.size(); ++index)
			{
				Rhi::TextureDesc textureDesc{};
				textureDesc.DebugName = "Swapchain color";
				textureDesc.Dimension = Rhi::TextureDimension::Texture2D;
				textureDesc.Extent = { extent.Width, extent.Height, 1 };
				textureDesc.PixelFormat = format;
				textureDesc.Usage = Rhi::TextureUsage::ColorAttachment;
				textures.push_back(std::make_unique<VulkanTexture>(state, newImages[index], textureDesc));

				Rhi::TextureViewDesc viewDesc{};
				viewDesc.DebugName = "Swapchain color view";
				viewDesc.Dimension = Rhi::TextureViewDimension::Texture2D;
				viewDesc.PixelFormat = format;
				views.push_back(std::make_unique<VulkanTextureView>(
					state, *textures.back(), imageViews[index], viewDesc));
			}

			session.SetImages(swapchain.swapchain, static_cast<std::uint32_t>(views.size()));
			return true;
		}
		catch (...)
		{
			DestroySwapchain();
			throw;
		}
	}

	void VulkanSwapchain::DestroySwapchain()
	{
		RetireLostVulkanDevice(*state);
		session.Invalidate();
		extent = {};
		format = Rhi::Format::Undefined;
		colorSpace = Rhi::SwapchainColorSpace::Undefined;
		views.clear();
		textures.clear();

		if (!imageViews.empty() && swapchain.swapchain != VK_NULL_HANDLE)
		{
			swapchain.destroy_image_views(imageViews);
			imageViews.clear();
		}

		if (swapchain.swapchain != VK_NULL_HANDLE)
		{
			vkb::destroy_swapchain(swapchain);
			swapchain = {};
		}
	}

	Rhi::PresentMode VulkanSwapchain::GetPresentMode() const
	{
		switch (swapchain.present_mode)
		{
		case VK_PRESENT_MODE_IMMEDIATE_KHR:
			return Rhi::PresentMode::Immediate;
		case VK_PRESENT_MODE_MAILBOX_KHR:
			return Rhi::PresentMode::Mailbox;
		default:
			return Rhi::PresentMode::Fifo;
		}
	}

} // namespace Swim::RhiVulkan
