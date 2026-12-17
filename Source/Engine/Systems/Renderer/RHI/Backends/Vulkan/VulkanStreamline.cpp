#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanStreamline.h"

#if SWIM_WITH_STREAMLINE

	#include "Engine/Platform/Window.h"
	#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineCore.h"
	#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Commands/VulkanCommandList.h"
	#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanDeviceState.h"
	#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanFormatUtils.h"
	#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanResourceState.h"
	#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanTextureViews.h"
	#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Resources/VulkanTexture.h"

namespace Swim::RhiVulkan
{

	namespace
	{

		class StreamlineDevice final : public RhiStreamline::CoreDevice
		{

		  public:

			StreamlineDevice(std::shared_ptr<RhiStreamline::Runtime> runtimeValue, std::shared_ptr<VulkanDeviceState> stateValue)
				: CoreDevice(std::move(runtimeValue)), state(std::move(stateValue))
			{
			}

		  protected:

			// Vulkan has no image descriptions to query: Streamline is given the image, a view of
			// it, its layout in that state and how it was created.
			sl::Resource ToResource(Rhi::Texture& texture, Rhi::ResourceState resourceState) override
			{
				auto& native = static_cast<VulkanTexture&>(texture);
				const auto& desc = native.GetDesc();
				const VkImage image = FromNativeHandle<VkImage>(native.GetNativeHandle());
				const VkFormat format = ToVkFormat(desc.PixelFormat);
				const VkImageAspectFlags aspect = GetVulkanTextureViewAspect(desc.PixelFormat, Rhi::TextureAspect::Automatic);
				const VulkanTexture::ViewKey key{ static_cast<std::uint32_t>(VK_IMAGE_VIEW_TYPE_2D), static_cast<std::uint32_t>(format),
					aspect, 0, desc.MipLevels, 0, 1 };
				const VkImageView view = native.GetOrCreateView(key,
					[&]
					{
						VkImageViewCreateInfo info{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
						info.image = image;
						info.viewType = VK_IMAGE_VIEW_TYPE_2D;
						info.format = format;
						info.subresourceRange = { aspect, 0, desc.MipLevels, 0, 1 };
						VkImageView created = VK_NULL_HANDLE;
						state->Dispatch.vkCreateImageView(state->Device.device, &info, nullptr, &created);
						return created;
					});
				sl::Resource resource(sl::ResourceType::eTex2d, reinterpret_cast<void*>(image), nullptr, reinterpret_cast<void*>(view),
					static_cast<std::uint32_t>(GetTextureState(desc, resourceState).Layout));
				resource.width = desc.Extent.Width;
				resource.height = desc.Extent.Height;
				resource.nativeFormat = static_cast<std::uint32_t>(format);
				resource.mipLevels = desc.MipLevels;
				resource.arrayLayers = desc.ArrayLayers;
				resource.flags = 0;
				resource.usage = ToVkImageUsage(desc.Usage);
				return resource;
			}

			sl::CommandBuffer* NativeList(Rhi::CommandList& commands) override
			{
				return reinterpret_cast<sl::CommandBuffer*>(static_cast<VulkanCommandList&>(commands).GetCommandBuffer());
			}

			void RestoreList(Rhi::CommandList& commands) override { static_cast<VulkanCommandList&>(commands).ForgetNativeState(); }

		  private:

			std::shared_ptr<VulkanDeviceState> state;

		};

		// VkWin32SurfaceCreateInfoKHR, without the platform headers in the function tables.
		struct Win32SurfaceInfo
		{
			VkStructureType sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
			const void* pNext = nullptr;
			VkFlags flags = 0;
			HINSTANCE hinstance = nullptr;
			HWND hwnd = nullptr;
		};

		using CreateWin32Surface = VkResult(VKAPI_PTR*)(VkInstance, const Win32SurfaceInfo*, const VkAllocationCallbacks*, VkSurfaceKHR*);

	} // namespace

	bool CreateStreamlineSurface(const VulkanInstanceState& instance, Platform::Window& window, VkSurfaceKHR& surface)
	{
		if (!instance.Streamline)
		{
			return false;
		}

		const auto handle = window.GetNativeHandle();
		auto* lookup = reinterpret_cast<PFN_vkGetInstanceProcAddr>(RhiStreamline::GetVulkanInstanceProcAddr(*instance.Streamline));
		auto* create = lookup ? reinterpret_cast<CreateWin32Surface>(lookup(instance.Instance.instance, "vkCreateWin32SurfaceKHR")) : nullptr;

		if (!handle.IsValid() || handle.Type != Platform::NativeWindowType::Win32 || !create)
		{
			return false;
		}

		Win32SurfaceInfo info;
		info.hinstance = GetModuleHandleW(nullptr);
		info.hwnd = static_cast<HWND>(handle.Window);
		surface = VK_NULL_HANDLE;
		return create(instance.Instance.instance, &info, nullptr, &surface) == VK_SUCCESS;
	}

	bool DestroyStreamlineSurface(const VulkanInstanceState& instance, VkSurfaceKHR surface)
	{
		if (!instance.Streamline)
		{
			return false;
		}

		instance.Dispatch.vkDestroySurfaceKHR(instance.Instance.instance, surface, nullptr);
		return true;
	}

	std::unique_ptr<RhiStreamline::Device> AttachStreamline(
		const std::shared_ptr<RhiStreamline::Runtime>& runtime, const std::shared_ptr<VulkanDeviceState>& state)
	{
		if (!runtime)
		{
			return nullptr;
		}

		{
			std::scoped_lock lock(runtime->Mutex);

			if (runtime->Attached)
			{
				return nullptr;
			}

			runtime->Attached = true;
		}

		sl::AdapterInfo adapter{};
		adapter.vkPhysicalDevice = state->Device.physical_device.physical_device;
		auto attached = std::make_unique<StreamlineDevice>(runtime, state);
		attached->Start(adapter, state->Device.physical_device.properties.deviceName);

		if (!attached->Useful())
		{
			return nullptr;
		}

		return attached;
	}

} // namespace Swim::RhiVulkan

#else

namespace Swim::RhiVulkan
{

	bool CreateStreamlineSurface(const VulkanInstanceState&, Platform::Window&, VkSurfaceKHR&) { return false; }

	bool DestroyStreamlineSurface(const VulkanInstanceState&, VkSurfaceKHR) { return false; }

	std::unique_ptr<RhiStreamline::Device> AttachStreamline(const std::shared_ptr<RhiStreamline::Runtime>&, const std::shared_ptr<VulkanDeviceState>&)
	{
		return nullptr;
	}

} // namespace Swim::RhiVulkan

#endif
