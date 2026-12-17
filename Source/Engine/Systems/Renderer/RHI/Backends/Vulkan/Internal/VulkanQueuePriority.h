#pragma once

#include <volk.h>

#include <string>

namespace Swim::RhiVulkan
{

	// Global queue priority (VK_KHR_global_priority / VK_EXT_global_priority) for the devices the
	// device builder creates. The builder fills each VkDeviceQueueCreateInfo itself and has no hook
	// for its extension chain, so the instance procedure lookup it is given is wrapped: its
	// vkCreateDevice adds the priority to every queue (and the extension), trying realtime, then
	// high, and falls back to the request as given when the driver refuses (VK_ERROR_NOT_PERMITTED)
	// or lacks the extension. Windows only (the loader's own exports are used for the queries);
	// elsewhere the lookup passes through unchanged.

	// The lookup to give vkb::InstanceBuilder. It keeps its own reference to the Vulkan loader for
	// the process lifetime (the builder caches entry points for that long).
	// keep: use `real` itself (a layer such as Streamline's lookup) instead of the loader's export.
	PFN_vkGetInstanceProcAddr WrapInstanceProcAddr(PFN_vkGetInstanceProcAddr real, bool keep = false);

	// Scopes one device creation: while it lives, created devices ask for a raised priority.
	class QueuePriorityRequest
	{

	  public:

		explicit QueuePriorityRequest(bool high);

		~QueuePriorityRequest();

		QueuePriorityRequest(const QueuePriorityRequest&) = delete;

		QueuePriorityRequest& operator=(const QueuePriorityRequest&) = delete;

	};

	// What the last device creation was granted: "realtime", "high", "normal (...reason)".
	std::string GetGrantedQueuePriority();

} // namespace Swim::RhiVulkan
