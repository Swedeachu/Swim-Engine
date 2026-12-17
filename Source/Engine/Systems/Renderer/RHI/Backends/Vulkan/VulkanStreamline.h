#pragma once

#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineDevice.h"

#include <volk.h>

#include <memory>

namespace Swim::Platform
{

	class Window;

} // namespace Swim::Platform

namespace Swim::RhiVulkan
{

	struct VulkanDeviceState;
	struct VulkanInstanceState;

	// Window surfaces of an instance with Streamline go through its lookup too (it follows the
	// window of each); false without Streamline, and the platform's calls are used instead.
	bool CreateStreamlineSurface(const VulkanInstanceState& instance, Platform::Window& window, VkSurfaceKHR& surface);

	bool DestroyStreamlineSurface(const VulkanInstanceState& instance, VkSurfaceKHR surface);

	// Null when no Streamline feature works on the device's adapter. The device must have been
	// created through the runtime's function lookup (Streamline adds its extensions and queues).
	std::unique_ptr<RhiStreamline::Device> AttachStreamline(
		const std::shared_ptr<RhiStreamline::Runtime>& runtime, const std::shared_ptr<VulkanDeviceState>& state);

} // namespace Swim::RhiVulkan
