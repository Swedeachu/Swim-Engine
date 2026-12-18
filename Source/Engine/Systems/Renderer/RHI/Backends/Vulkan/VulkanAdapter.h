#pragma once

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanDeviceState.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanAdapterInfo.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanFormatUtils.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanNativeHandle.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanQueuePriority.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanDevice.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanQueue.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanStreamline.h"
#include "Engine/Systems/Renderer/RHI/RhiContracts.h"

#include <vk_mem_alloc.h>
#include <volk.h>
#include <VkBootstrap.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

namespace Swim::RhiVulkan
{

	class VulkanAdapter final : public Rhi::Adapter
	{

	  public:

		VulkanAdapter(std::shared_ptr<VulkanInstanceState> instance, vkb::PhysicalDevice physicalDevice, QueueFamilySelection queueFamilies)
			: instance(std::move(instance)), physicalDevice(std::move(physicalDevice)), queueFamilies(queueFamilies),
			  info(BuildAdapterInfo(this->instance->Dispatch, this->physicalDevice))
		{
			VkPhysicalDeviceFeatures optionalFeatures{};
			optionalFeatures.imageCubeArray = VK_TRUE;
			info.Capabilities.SampledCubeArray = this->physicalDevice.enable_features_if_present(optionalFeatures);
			// BC1-7 sampling (cooked textures are BC7); every desktop GPU has it.
			VkPhysicalDeviceFeatures blockCompression{};
			blockCompression.textureCompressionBC = VK_TRUE;
			info.Capabilities.BcTextureCompression = this->physicalDevice.enable_features_if_present(blockCompression);
			// Anisotropic filtering: enabled when present (samplers fall back to plain filtering).
			VkPhysicalDeviceFeatures anisotropy{};
			anisotropy.samplerAnisotropy = VK_TRUE;
			info.Capabilities.SamplerAnisotropy = this->physicalDevice.enable_features_if_present(anisotropy);
			info.Capabilities.MaxSamplerAnisotropy =
				info.Capabilities.SamplerAnisotropy ? std::max(this->physicalDevice.properties.limits.maxSamplerAnisotropy, 1.0f) : 1.0f;
			VkPhysicalDeviceFeatures extendedStorage{};
			extendedStorage.shaderStorageImageExtendedFormats = VK_TRUE;
			info.Capabilities.StorageImageExtendedFormats = this->physicalDevice.enable_features_if_present(extendedStorage);
			// Bindless tables are rewritten while earlier frames are still pending, which
			// needs update-unused-while-pending on top of the required indexing features.
			VkPhysicalDeviceVulkan12Features bindlessFeatures{};
			bindlessFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
			bindlessFeatures.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
			info.Capabilities.BindlessDescriptors = info.Capabilities.DescriptorIndexing &&
				info.Capabilities.Descriptors.MaxBindlessSampledTextures > 0 && info.Capabilities.Descriptors.MaxBindlessSamplers > 0 &&
				this->physicalDevice.enable_extension_features_if_present(bindlessFeatures);
			info.Capabilities.HdrSwapchain = this->instance->SwapchainColorSpaceEnabled;
			ReportAdapterInfo(this->instance->Diagnostics, info);
		}

		std::uintptr_t GetNativeHandle() const override { return ToNativeHandle(physicalDevice.physical_device); }

		const Rhi::AdapterInfo& GetInfo() const override { return info; }

		std::unique_ptr<Rhi::Device> CreateDevice() override
		{
			if (!queueFamilies.IsValid())
			{
				return nullptr;
			}

			std::vector<vkb::CustomQueueDescription> queueDescriptions;
			std::vector<std::uint32_t> uniqueFamilies;
			// A second queue of the graphics family presents, so a present that blocks (until its
			// frame's GPU work is done, or while the image crosses to another adapter) never holds
			// the queue the next frame is submitted to.
			const auto families = physicalDevice.get_queue_families();
			// SWIM_PRESENT_QUEUE=shared presents on the graphics queue (diagnostics: compare the two).
			const char* presentQueueMode = std::getenv("SWIM_PRESENT_QUEUE");
			const bool separatePresentQueue = queueFamilies.Graphics < families.size() && families[queueFamilies.Graphics].queueCount >= 2 &&
				!(presentQueueMode && std::string_view(presentQueueMode) == "shared");

			for (std::uint32_t family : { queueFamilies.Graphics, queueFamilies.Compute, queueFamilies.Transfer })
			{
				if (std::find(uniqueFamilies.begin(), uniqueFamilies.end(), family) == uniqueFamilies.end())
				{
					uniqueFamilies.push_back(family);
					queueDescriptions.emplace_back(family,
						family == queueFamilies.Graphics && separatePresentQueue ? std::vector<float>{ 1.0f, 1.0f } : std::vector<float>{ 1.0f });
				}
			}

			auto selectedDevice = physicalDevice;
			const auto extensions = selectedDevice.get_available_extensions();
			auto faultFeatures = QueryDeviceFaultFeatures(instance->Dispatch, selectedDevice.physical_device,
				HasExtension(extensions, VK_EXT_DEVICE_FAULT_EXTENSION_NAME), instance->RequestDeviceFaultDiagnostics);
			const bool faultEnabled = faultFeatures.deviceFault != VK_FALSE;
			const char* statisticsMode = std::getenv("SWIM_PIPELINE_STATS");
			const bool statisticsEnabled = statisticsMode && std::string_view(statisticsMode) == "1" &&
				HasExtension(extensions, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
			VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR statisticsFeatures{
				VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR
			};
			statisticsFeatures.pipelineExecutableInfo = VK_TRUE;

			if (statisticsEnabled)
			{
				selectedDevice.enable_extension_if_present(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
			}

			if (faultEnabled)
			{
				selectedDevice.enable_extension_if_present(VK_EXT_DEVICE_FAULT_EXTENSION_NAME);
			}

			// Inline ray queries: acceleration structures (with their deferred host operations) and
			// the ray query extension, when all three are there.
			const bool rayQueryEnabled = info.Capabilities.RayQuery && HasExtension(extensions, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) &&
				HasExtension(extensions, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME) &&
				HasExtension(extensions, VK_KHR_RAY_QUERY_EXTENSION_NAME);
			VkPhysicalDeviceAccelerationStructureFeaturesKHR structureFeatures{
				VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR
			};
			structureFeatures.accelerationStructure = VK_TRUE;
			VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR };
			rayQueryFeatures.rayQuery = VK_TRUE;

			if (rayQueryEnabled)
			{
				selectedDevice.enable_extension_if_present(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
				selectedDevice.enable_extension_if_present(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
				selectedDevice.enable_extension_if_present(VK_KHR_RAY_QUERY_EXTENSION_NAME);
			}

			vkb::DeviceBuilder builder{ selectedDevice };
			builder.custom_queue_setup(queueDescriptions);

			if (faultEnabled)
			{
				builder.add_pNext(&faultFeatures);
			}

			if (statisticsEnabled)
			{
				builder.add_pNext(&statisticsFeatures);
			}

			if (rayQueryEnabled)
			{
				builder.add_pNext(&structureFeatures);
				builder.add_pNext(&rayQueryFeatures);
			}

			std::optional<vkb::Result<vkb::Device>> built;
			{
				const QueuePriorityRequest priority(instance->HighPriorityGraphicsQueue);
				built.emplace(builder.build());
			}
			auto deviceResult = std::move(*built);

			if (!deviceResult)
			{
				if (instance->Diagnostics.Log)
				{
					instance->Diagnostics.Log->Record(Rhi::DiagnosticSeverity::Error, "VulkanDeviceCreation",
						deviceResult.error().message() + "; native result=" + std::to_string(deviceResult.vk_result()));
				}

				if (deviceResult.vk_result() == VK_ERROR_DEVICE_LOST)
				{
					throw Rhi::DeviceLostError();
				}

				return nullptr;
			}

			auto deviceState = std::make_shared<VulkanDeviceState>();
			deviceState->Instance = instance;
			deviceState->DeviceFaultEnabled = faultEnabled;
			deviceState->PipelineStatisticsEnabled = statisticsEnabled;
			deviceState->RayQueryEnabled = rayQueryEnabled;
			deviceState->Diagnostics = std::make_shared<Rhi::DeviceDiagnostics>(faultEnabled);
			deviceState->Device = std::move(deviceResult).value();
			deviceState->QueueFamilies = queueFamilies;
			deviceState->QueueProperties = deviceState->Device.physical_device.get_queue_families();
			volk::volkLoadDeviceTable(&deviceState->Dispatch, deviceState->Device.device);

			deviceState->AllocatorFunctions.vkGetInstanceProcAddr = deviceState->Instance->Instance.fp_vkGetInstanceProcAddr;
			deviceState->AllocatorFunctions.vkGetDeviceProcAddr = deviceState->Device.fp_vkGetDeviceProcAddr;

			VmaAllocatorCreateInfo allocatorInfo{};
			allocatorInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
			deviceState->MemoryBudgetEnabled = info.Capabilities.MemoryBudget;
			deviceState->BindlessDescriptorsEnabled = info.Capabilities.BindlessDescriptors;
			deviceState->SamplerAnisotropyEnabled = info.Capabilities.SamplerAnisotropy;
			deviceState->DescriptorIndexing.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES;
			VkPhysicalDeviceProperties2 indexingProperties{};
			indexingProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
			indexingProperties.pNext = &deviceState->DescriptorIndexing;
			instance->Dispatch.vkGetPhysicalDeviceProperties2(deviceState->Device.physical_device.physical_device, &indexingProperties);
			deviceState->DescriptorIndexing.pNext = nullptr;

			if (deviceState->MemoryBudgetEnabled)
			{
				allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
			}

			allocatorInfo.physicalDevice = deviceState->Device.physical_device.physical_device;
			allocatorInfo.device = deviceState->Device.device;
			allocatorInfo.instance = deviceState->Instance->Instance.instance;
			allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
			allocatorInfo.pVulkanFunctions = &deviceState->AllocatorFunctions;

			if (CheckVulkanResult(*deviceState, vmaCreateAllocator(&allocatorInfo, &deviceState->Allocator), "vmaCreateAllocator") !=
				VK_SUCCESS)
			{
				return nullptr;
			}

			VkQueue graphicsQueueHandle = VK_NULL_HANDLE;
			VkQueue computeQueueHandle = VK_NULL_HANDLE;
			VkQueue transferQueueHandle = VK_NULL_HANDLE;
			deviceState->Dispatch.vkGetDeviceQueue(deviceState->Device.device, queueFamilies.Graphics, 0, &graphicsQueueHandle);
			deviceState->Dispatch.vkGetDeviceQueue(deviceState->Device.device, queueFamilies.Compute, 0, &computeQueueHandle);
			deviceState->Dispatch.vkGetDeviceQueue(deviceState->Device.device, queueFamilies.Transfer, 0, &transferQueueHandle);

			if (graphicsQueueHandle == VK_NULL_HANDLE || computeQueueHandle == VK_NULL_HANDLE || transferQueueHandle == VK_NULL_HANDLE)
			{
				return nullptr;
			}

			SetVulkanObjectName(*deviceState, VK_OBJECT_TYPE_DEVICE, ToNativeHandle(deviceState->Device.device), "Swim device");
			SetVulkanObjectName(*deviceState, VK_OBJECT_TYPE_QUEUE, ToNativeHandle(graphicsQueueHandle), "Swim graphics/present queue");

			if (computeQueueHandle != graphicsQueueHandle)
			{
				SetVulkanObjectName(*deviceState, VK_OBJECT_TYPE_QUEUE, ToNativeHandle(computeQueueHandle), "Swim compute queue");
			}

			if (transferQueueHandle != graphicsQueueHandle && transferQueueHandle != computeQueueHandle)
			{
				SetVulkanObjectName(*deviceState, VK_OBJECT_TYPE_QUEUE, ToNativeHandle(transferQueueHandle), "Swim transfer queue");
			}

			auto graphicsQueueMutex = std::make_shared<std::mutex>();
			deviceState->PresentationQueue = graphicsQueueHandle;
			deviceState->PresentationQueueMutex = graphicsQueueMutex;

			if (separatePresentQueue)
			{
				VkQueue presentQueueHandle = VK_NULL_HANDLE;
				deviceState->Dispatch.vkGetDeviceQueue(deviceState->Device.device, queueFamilies.Graphics, 1, &presentQueueHandle);

				if (presentQueueHandle != VK_NULL_HANDLE)
				{
					SetVulkanObjectName(*deviceState, VK_OBJECT_TYPE_QUEUE, ToNativeHandle(presentQueueHandle), "Swim present queue");
					deviceState->PresentationQueue = presentQueueHandle;
					deviceState->PresentationQueueMutex = std::make_shared<std::mutex>();
				}
			}
			auto computeQueueMutex = computeQueueHandle == graphicsQueueHandle ? graphicsQueueMutex : std::make_shared<std::mutex>();
			std::shared_ptr<std::mutex> transferQueueMutex;

			if (transferQueueHandle == graphicsQueueHandle)
			{
				transferQueueMutex = graphicsQueueMutex;
			}
			else if (transferQueueHandle == computeQueueHandle)
			{
				transferQueueMutex = computeQueueMutex;
			}
			else
			{
				transferQueueMutex = std::make_shared<std::mutex>();
			}

			deviceState->QueueMutexes = { graphicsQueueMutex, computeQueueMutex, transferQueueMutex };

			auto graphicsQueue = std::make_unique<VulkanQueue>(
				deviceState, Rhi::QueueType::Graphics, graphicsQueueHandle, queueFamilies.Graphics, graphicsQueueMutex);
			auto computeQueue = std::make_unique<VulkanQueue>(
				deviceState, Rhi::QueueType::Compute, computeQueueHandle, queueFamilies.Compute, computeQueueMutex);
			auto transferQueue = std::make_unique<VulkanQueue>(
				deviceState, Rhi::QueueType::Transfer, transferQueueHandle, queueFamilies.Transfer, transferQueueMutex);
			graphicsQueue->EnableProgress();
			computeQueue->EnableProgress();
			transferQueue->EnableProgress();

			auto upscaling = AttachStreamline(instance->Streamline, deviceState);
			auto device = std::make_unique<VulkanDevice>(
				std::move(deviceState), info, std::move(graphicsQueue), std::move(computeQueue), std::move(transferQueue));
			device->SetStreamline(std::move(upscaling));
			return device;
		}

	  private:

		std::shared_ptr<VulkanInstanceState> instance;
		vkb::PhysicalDevice physicalDevice{};
		QueueFamilySelection queueFamilies{};
		Rhi::AdapterInfo info{};

	};

} // namespace Swim::RhiVulkan
