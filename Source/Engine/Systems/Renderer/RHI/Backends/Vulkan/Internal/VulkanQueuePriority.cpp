#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanQueuePriority.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace Swim::RhiVulkan
{

	namespace
	{

		PFN_vkGetInstanceProcAddr realProcAddr = nullptr;
		PFN_vkCreateDevice realCreateDevice = nullptr;
		std::atomic<bool> requested{ false };
		std::mutex grantedMutex;
		std::string granted = "normal (not requested)";

		void SetGranted(std::string value)
		{
			std::scoped_lock lock(grantedMutex);
			granted = std::move(value);
		}

#ifdef _WIN32
		HMODULE Loader()
		{
			static HMODULE module = LoadLibraryW(L"vulkan-1.dll"); // Held for the process lifetime.
			return module;
		}

		template <typename T> T LoaderExport(const char* name)
		{
			return Loader() ? reinterpret_cast<T>(GetProcAddress(Loader(), name)) : nullptr;
		}

		// The priorities a queue family supports, highest first, when the driver can report them.
		std::vector<VkQueueGlobalPriorityKHR> SupportedPriorities(VkPhysicalDevice device, std::uint32_t family, bool canQuery)
		{
			const std::vector<VkQueueGlobalPriorityKHR> all{ VK_QUEUE_GLOBAL_PRIORITY_REALTIME_KHR, VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR };
			auto* properties2 = LoaderExport<PFN_vkGetPhysicalDeviceQueueFamilyProperties2>("vkGetPhysicalDeviceQueueFamilyProperties2");

			if (!canQuery || !properties2)
			{
				return all;
			}

			std::uint32_t count = 0;
			properties2(device, &count, nullptr);
			std::vector<VkQueueFamilyGlobalPriorityPropertiesKHR> priorities(count, { VK_STRUCTURE_TYPE_QUEUE_FAMILY_GLOBAL_PRIORITY_PROPERTIES_KHR });
			std::vector<VkQueueFamilyProperties2> families(count, { VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2 });

			for (std::uint32_t i = 0; i < count; ++i)
			{
				families[i].pNext = &priorities[i];
			}

			properties2(device, &count, families.data());

			if (family >= count)
			{
				return all;
			}

			std::vector<VkQueueGlobalPriorityKHR> result;

			for (const auto candidate : all)
			{
				const auto& p = priorities[family];

				if (std::find(p.priorities, p.priorities + std::min(p.priorityCount, std::uint32_t(VK_MAX_GLOBAL_PRIORITY_SIZE_KHR)), candidate) !=
					p.priorities + std::min(p.priorityCount, std::uint32_t(VK_MAX_GLOBAL_PRIORITY_SIZE_KHR)))
				{
					result.push_back(candidate);
				}
			}

			return result;
		}

		VkResult VKAPI_CALL CreateDevice(
			VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* info, const VkAllocationCallbacks* allocator, VkDevice* device)
		{
			auto* enumerate = LoaderExport<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");

			if (!requested.load() || !enumerate || !info)
			{
				SetGranted(requested.load() ? "normal (no loader exports)" : "normal (not requested)");
				return realCreateDevice(physicalDevice, info, allocator, device);
			}

			std::uint32_t count = 0;
			enumerate(physicalDevice, nullptr, &count, nullptr);
			std::vector<VkExtensionProperties> available(count);
			enumerate(physicalDevice, nullptr, &count, available.data());
			const auto has = [&](const char* name)
			{
				return std::any_of(available.begin(), available.end(),
					[&](const VkExtensionProperties& e)
					{
						return std::strcmp(e.extensionName, name) == 0;
					});
			};
			const char* extension = has(VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME) ? VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME
				: has(VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME)				   ? VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME
																			   : nullptr;

			if (!extension)
			{
				SetGranted("normal (the driver has no global priority extension)");
				return realCreateDevice(physicalDevice, info, allocator, device);
			}

			// The KHR extension includes the per-family query; the EXT one needs its query extension.
			const bool canQuery = std::strcmp(extension, VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME) == 0 || has(VK_EXT_GLOBAL_PRIORITY_QUERY_EXTENSION_NAME);
			std::vector<const char*> extensions(info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);

			if (std::none_of(extensions.begin(), extensions.end(),
					[&](const char* name)
					{
						return std::strcmp(name, extension) == 0;
					}))
			{
				extensions.push_back(extension);
			}

			std::string tried;

			for (const auto priority : { VK_QUEUE_GLOBAL_PRIORITY_REALTIME_KHR, VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR })
			{
				std::vector<VkDeviceQueueCreateInfo> queues(info->pQueueCreateInfos, info->pQueueCreateInfos + info->queueCreateInfoCount);
				std::vector<VkDeviceQueueGlobalPriorityCreateInfoKHR> chains(queues.size());
				bool any = false;

				// Only priorities the driver lists for a family are asked for: a refused request fails
				// device creation, and the loader reports that failure as an error message.
				for (std::size_t i = 0; i < queues.size(); ++i)
				{
					const auto supported = SupportedPriorities(physicalDevice, queues[i].queueFamilyIndex, canQuery);

					if (std::find(supported.begin(), supported.end(), priority) == supported.end())
					{
						continue;
					}

					chains[i] = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR, queues[i].pNext, priority };
					queues[i].pNext = &chains[i];
					any = true;
				}

				const char* label = priority == VK_QUEUE_GLOBAL_PRIORITY_REALTIME_KHR ? "realtime" : "high";

				if (!any)
				{
					tried += std::string(tried.empty() ? "" : ", ") + label + " not listed by the driver";
					continue;
				}

				VkDeviceCreateInfo raised = *info;
				raised.queueCreateInfoCount = static_cast<std::uint32_t>(queues.size());
				raised.pQueueCreateInfos = queues.data();
				raised.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
				raised.ppEnabledExtensionNames = extensions.data();
				const VkResult result = realCreateDevice(physicalDevice, &raised, allocator, device);

				if (result == VK_SUCCESS)
				{
					SetGranted(std::string(priority == VK_QUEUE_GLOBAL_PRIORITY_REALTIME_KHR ? "realtime" : "high") + " (" + extension + ")");
					return result;
				}

				tried += std::string(tried.empty() ? "" : ", ") + label + " refused (" + std::to_string(result) + ")";

				if (result != VK_ERROR_NOT_PERMITTED_KHR && result != VK_ERROR_INITIALIZATION_FAILED)
				{
					break;
				}
			}

			SetGranted("normal (" + std::string(extension) + ": " + tried + ")");
			return realCreateDevice(physicalDevice, info, allocator, device);
		}
#endif

		PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char* name)
		{
			const auto function = realProcAddr(instance, name);
#ifdef _WIN32
			if (function && name && std::strcmp(name, "vkCreateDevice") == 0)
			{
				realCreateDevice = reinterpret_cast<PFN_vkCreateDevice>(function);
				return reinterpret_cast<PFN_vkVoidFunction>(&CreateDevice);
			}
#endif
			return function;
		}

	} // namespace

	PFN_vkGetInstanceProcAddr WrapInstanceProcAddr(PFN_vkGetInstanceProcAddr real, bool keep)
	{
#ifdef _WIN32
		if (auto* own = keep ? nullptr : LoaderExport<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr"))
		{
			real = own; // The loader reference this module holds stays valid for the process.
		}
#endif
		if (!realProcAddr)
		{
			realProcAddr = real;
		}

		return &GetInstanceProcAddr;
	}

	QueuePriorityRequest::QueuePriorityRequest(bool high) { requested = high; }

	QueuePriorityRequest::~QueuePriorityRequest() { requested = false; }

	std::string GetGrantedQueuePriority()
	{
		std::scoped_lock lock(grantedMutex);
		return granted;
	}

} // namespace Swim::RhiVulkan
