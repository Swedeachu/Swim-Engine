#pragma once

#include "Engine/Systems/Renderer/RHI/RhiDiagnostics.h"
#include "Engine/Systems/Renderer/RHI/RhiUpscaling.h"

#include <memory>

namespace Swim::RhiStreamline
{

	// NVIDIA Streamline (DLSS upscaling, DLSS frame generation, Reflex) for the D3D12 and Vulkan
	// backends. The runtime is loaded once per graphics system from Streamline/ beside the
	// executable, after its signature checks out; null when it is missing, unsigned or fails to
	// start (and always off Windows). Hooking is manual: a backend keeps its native objects and
	// goes through Streamline only for what it intercepts (D3D12: queue and swapchain creation and
	// presentation; Vulkan: the whole function lookup, which Streamline passes through except for
	// instance, device, surface and swapchain calls).
	class Runtime;

	enum class Api
	{
		D3D12,
		Vulkan
	};

	// features: Rhi::UpscalerFeature bits (Reflex and PCL always load).
	std::shared_ptr<Runtime> Load(Rhi::DiagnosticLog& log, Api api, std::uint32_t features = ~0u);

	// Vulkan: Streamline's vkGetInstanceProcAddr (a PFN_vkGetInstanceProcAddr), for every Vulkan
	// call of the system that loaded it. Null for a D3D12 runtime.
	void* GetVulkanInstanceProcAddr(const Runtime& runtime);

	// slShutdown now (once; features are off afterwards). Vulkan calls it before destroying its
	// device: frame generation frees its device objects there.
	void ShutDown(Runtime& runtime);

	// What a device with Streamline adds to the upscaler: the swapchain's part.
	class Device : public Rhi::Upscaler
	{

	  public:

		// Whether the next swapchain should be built with frame generation loaded; the swapchain
		// reports what it built with (frame generation is loaded only for its own swapchain).
		virtual bool FrameGenerationWanted() const = 0;

		virtual void LoadFrameGeneration(bool loaded) = 0;

		// Around each present, on the presenting thread.
		virtual void PresentStart() = 0;

		virtual void PresentEnd() = 0;

	};

} // namespace Swim::RhiStreamline
