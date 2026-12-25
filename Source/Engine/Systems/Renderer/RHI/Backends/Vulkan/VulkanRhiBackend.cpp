#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanRhiBackend.h"
#include "Engine/Platform/Internal/VulkanWsi.h"
#include "Engine/Platform/Window.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanDeviceState.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanQueuePriority.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanQueueFamilies.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanAdapter.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanGraphicsSystem.h"

#include <mutex>

#include <volk.h>
#include <VkBootstrap.h>

#include <memory>
#include <vector>

namespace Swim::RhiVulkan
{

	namespace
	{

		VkPhysicalDeviceFeatures GetRequiredDeviceFeatures(const Rhi::ValidationChecks& checks)
		{
			auto features = GetValidationDeviceFeatures(checks);
			// GPU-driven draws: many commands per indirect call, and per-draw record
			// indices carried in FirstInstance.
			features.multiDrawIndirect = VK_TRUE;
			features.drawIndirectFirstInstance = VK_TRUE;
			return features;
		}

		VkPhysicalDeviceVulkan11Features GetRequiredVulkan11Features(const Rhi::ValidationChecks& checks)
		{
			auto features = GetValidationVulkan11Features(checks);
			features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
			// Slang's Vulkan SPIR-V path can declare DrawParameters for graphics
			// entry points that consume draw built-ins. Requiring the promoted 1.1
			// feature keeps every generated module valid at vkCreateShaderModule.
			features.shaderDrawParameters = VK_TRUE;
			return features;
		}

		VkPhysicalDeviceVulkan12Features GetRequiredVulkan12Features(const Rhi::ValidationChecks& checks)
		{
			auto features = GetValidationVulkan12Features(checks);
			features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
			features.drawIndirectCount = VK_TRUE;
			features.descriptorIndexing = VK_TRUE;
			features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
			features.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
			features.descriptorBindingPartiallyBound = VK_TRUE;
			features.descriptorBindingVariableDescriptorCount = VK_TRUE;
			features.runtimeDescriptorArray = VK_TRUE;
			features.bufferDeviceAddress = VK_TRUE;
			features.timelineSemaphore = VK_TRUE;
			return features;
		}

		VkPhysicalDeviceVulkan13Features GetRequiredVulkan13Features()
		{
			VkPhysicalDeviceVulkan13Features features{};
			features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
			features.synchronization2 = VK_TRUE;
			features.dynamicRendering = VK_TRUE;
			return features;
		}

	} // namespace

	std::unique_ptr<Rhi::GraphicsSystem> CreateGraphicsSystem(const Rhi::GraphicsSystemDesc& desc)
	{
		auto log = desc.Diagnostics ? desc.Diagnostics : std::make_shared<Rhi::DiagnosticLog>();

		if (!Platform::Internal::AcquireVulkanLoader())
		{
			log->Record(Rhi::DiagnosticSeverity::Error, "VulkanLoader", "SDL could not load the Vulkan loader");
			return nullptr;
		}

		auto instance = std::make_shared<VulkanInstanceState>();
		instance->LoaderAcquired = true;
		instance->Diagnostics.Log = log;
		instance->Diagnostics.Echo = desc.EchoDiagnostics;
		instance->RequestDeviceFaultDiagnostics = desc.DeviceFaultDiagnostics;
		instance->HighPriorityGraphicsQueue = desc.HighPriorityGraphicsQueue;

		auto getInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(Platform::Internal::GetVulkanInstanceProcAddress());

		// Streamline wraps the whole function lookup, from before the instance exists: its library
		// stays loaded for the process (the device builder keeps the entry points it was first
		// given), started again when a later device wants features it was started without. Static,
		// not leaked: slShutdown has to run at exit, before its plugin libraries unload, or their
		// teardown calls into unloaded code.
		if (desc.Upscalers)
		{
			static std::mutex guard;
			static std::shared_ptr<RhiStreamline::Runtime> kept;
			static std::uint32_t loaded = 0;
			static bool tried = false;
			const std::scoped_lock lock(guard);

			// Not while another device uses it.
			if (!tried || (kept && kept.use_count() == 1 && (desc.UpscalerFeatures & ~loaded) != 0u))
			{
				tried = true;
				loaded |= desc.UpscalerFeatures;
				kept.reset();
				kept = RhiStreamline::Load(*log, RhiStreamline::Api::Vulkan, loaded);
			}

			if (kept)
			{
				instance->Streamline = kept;
				getInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(RhiStreamline::GetVulkanInstanceProcAddr(*kept));
			}
		}

		if (!getInstanceProcAddr)
		{
			log->Record(Rhi::DiagnosticSeverity::Error, "VulkanLoader", "Vulkan instance procedure address is unavailable");
			return nullptr;
		}

		const auto requiredExtensions = Platform::Internal::GetVulkanInstanceExtensions();

		if (requiredExtensions.empty())
		{
			log->Record(Rhi::DiagnosticSeverity::Error, "VulkanWSI", "SDL did not report Vulkan instance extensions");
			return nullptr;
		}

		volk::volkInitializeCustom(getInstanceProcAddr);

		// vk-bootstrap caches its global entry points for the process lifetime, so whoever gives
		// them must hold a loader reference that long: SDL releases its reference on platform
		// shutdown, and a later load need not map the DLL at the same address. On Windows the
		// wrapped lookup holds its own reference and adds the global queue priority at device
		// creation (VulkanQueuePriority.h); elsewhere vk-bootstrap loads the loader itself.
#ifdef _WIN32
		const PFN_vkGetInstanceProcAddr bootstrapProcAddr = WrapInstanceProcAddr(getInstanceProcAddr, instance->Streamline != nullptr);
		vkb::InstanceBuilder instanceBuilder{ bootstrapProcAddr };
#else
		vkb::InstanceBuilder instanceBuilder;
#endif
		instanceBuilder.set_app_name("Swim Engine").set_engine_name("Swim Engine").require_api_version(1, 3, 0).set_headless(true);

		for (const char* extension : requiredExtensions)
		{
			instanceBuilder.enable_extension(extension);
		}

		if (!ConfigureInstanceDiagnostics(instanceBuilder, instance->Diagnostics, desc, getInstanceProcAddr))
		{
			return nullptr;
		}

		// The first vk-bootstrap call fixes its entry points for the process: give it the same lookup.
#ifdef _WIN32
		const auto systemInfo = vkb::SystemInfo::get_system_info(bootstrapProcAddr);
#else
		const auto systemInfo = vkb::SystemInfo::get_system_info();
#endif

		if (!systemInfo)
		{
			log->Record(Rhi::DiagnosticSeverity::Error, "VulkanInstance", systemInfo.error().message());
			return nullptr;
		}

		instance->SwapchainColorSpaceEnabled = systemInfo->is_extension_available(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);

		if (instance->SwapchainColorSpaceEnabled)
		{
			instanceBuilder.enable_extension(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
		}

#ifdef VK_EXT_full_screen_exclusive
		instance->SurfaceCapabilities2Enabled = systemInfo->is_extension_available(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);

		if (instance->SurfaceCapabilities2Enabled)
		{
			instanceBuilder.enable_extension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
		}
#endif

		auto instanceResult = instanceBuilder.build();

		if (!instanceResult)
		{
			log->Record(Rhi::DiagnosticSeverity::Error, "VulkanInstance", instanceResult.error().message());
			return nullptr;
		}

		instance->Instance = std::move(instanceResult).value();

		if (instance->Diagnostics.DebugUtilsEnabled && instance->Instance.debug_messenger == VK_NULL_HANDLE)
		{
			log->Record(Rhi::DiagnosticSeverity::Error, "DebugMessenger", "Vulkan debug messenger was not created");
			return nullptr;
		}

		volk::volkLoadInstanceTable(&instance->Dispatch, instance->Instance.instance);

		auto selector = vkb::PhysicalDeviceSelector{ instance->Instance };
		selector.require_present(false)
			.set_minimum_version(1, 3)
			.add_required_extension(VK_KHR_SWAPCHAIN_EXTENSION_NAME)
			.set_required_features(GetRequiredDeviceFeatures(instance->Diagnostics.Checks))
			.set_required_features_11(GetRequiredVulkan11Features(instance->Diagnostics.Checks))
			.set_required_features_12(GetRequiredVulkan12Features(instance->Diagnostics.Checks))
			.set_required_features_13(GetRequiredVulkan13Features())
			.prefer_gpu_device_type(vkb::PreferredDeviceType::discrete)
			.allow_any_gpu_device_type(true);

		auto physicalDevicesResult = selector.select_devices();

		if (!physicalDevicesResult)
		{
			log->Record(Rhi::DiagnosticSeverity::Error, "VulkanAdapter", physicalDevicesResult.error().message());
			return nullptr;
		}

		auto physicalDevices = std::move(physicalDevicesResult).value();

		if (physicalDevices.empty())
		{
			return nullptr;
		}

		std::vector<std::unique_ptr<VulkanAdapter>> adapters;
		adapters.reserve(physicalDevices.size());

		for (auto& physicalDevice : physicalDevices)
		{
			const QueueFamilySelection queueFamilies = SelectQueueFamilies(instance->Instance.instance, physicalDevice);

			if (!queueFamilies.IsValid())
			{
				continue;
			}

#ifdef VK_EXT_memory_budget
			physicalDevice.enable_extension_if_present(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
#endif
#ifdef VK_EXT_full_screen_exclusive
			if (instance->SurfaceCapabilities2Enabled)
			{
				physicalDevice.enable_extension_if_present(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME);
			}
#endif
			adapters.push_back(std::make_unique<VulkanAdapter>(instance, std::move(physicalDevice), queueFamilies));
		}

		if (adapters.empty())
		{
			log->Record(
				Rhi::DiagnosticSeverity::Error, "VulkanAdapter", "No adapter satisfies the required graphics/presentation queue selection");
			return nullptr;
		}

		return std::make_unique<VulkanGraphicsSystem>(std::move(instance), std::move(adapters));
	}

	bool RegisterGraphicsBackend(Rhi::GraphicsFactory& factory)
	{
		return factory.Register(Rhi::GraphicsApi::Vulkan, &CreateGraphicsSystem);
	}

} // namespace Swim::RhiVulkan
