#pragma once
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"

#include <deque>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace Swim::Render
{

	// A persistent device-local buffer holding the bytes it was last given. Import copies them in
	// only when they differ from the last import, on the graphics queue in submission order, so
	// earlier frames finish reading the old contents first. The buffer keeps its identity across
	// frames (unlike a per-frame upload), so descriptor tables that bind it can be reused.
	class GpuRetainedBuffer
	{

	  public:
		GpuRetainedBuffer(Rhi::Device& deviceValue, std::string nameValue, Rhi::BufferUsage usageValue = Rhi::BufferUsage::Storage)
			: device(deviceValue), name(std::move(nameValue)), usage(usageValue)
		{
		}

		GpuRetainedBuffer(const GpuRetainedBuffer&) = delete;

		GpuRetainedBuffer& operator=(const GpuRetainedBuffer&) = delete;

		// Defined in GpuRecordUpload.cpp.
		GraphBuffer Import(RenderGraph& graph, std::span<const std::byte> bytes);

	  private:
		static constexpr std::uint64_t retiredFrames = 8; // Imports a replaced buffer outlives (frames in flight).

		Rhi::Device& device;
		std::string name;
		Rhi::BufferUsage usage;
		std::unique_ptr<Rhi::Buffer> buffer;
		std::uint64_t capacity = 0;
		std::vector<std::byte> contents;
		bool valid = false;
		std::uint64_t imports = 0;
		std::deque<std::pair<std::uint64_t, std::unique_ptr<Rhi::Buffer>>> retired;
	};

} // namespace Swim::Render
