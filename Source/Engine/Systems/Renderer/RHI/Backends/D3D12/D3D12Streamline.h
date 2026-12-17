#pragma once

#include "Engine/Systems/Renderer/RHI/Backends/D3D12/D3D12Objects.h"
#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineDevice.h"

#include <memory>

namespace Swim::RhiD3D12
{

	// Null when no Streamline feature works on this adapter. Sets the device for Streamline and
	// fills the state's hooked device (queue creation) and factory (swapchain creation); call
	// before the device's queues are created.
	std::unique_ptr<RhiStreamline::Device> AttachStreamline(
		const std::shared_ptr<RhiStreamline::Runtime>& runtime, D3D12DeviceState& state, const LUID& luid);

	// The legacy resource state for an RHI state (D3D12Barriers.cpp), as Streamline expects it.
	D3D12_RESOURCE_STATES ToD3D12ResourceState(Rhi::ResourceState state, bool compute);

} // namespace Swim::RhiD3D12
