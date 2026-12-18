#pragma once

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanDeviceState.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanNativeHandle.h"
#include "Engine/Systems/Renderer/RHI/RhiRayTracing.h"

#include <functional>
#include <memory>

namespace Swim::RhiVulkan
{

	class VulkanAccelerationStructure final : public Rhi::AccelerationStructure
	{

	  public:
		VulkanAccelerationStructure(std::shared_ptr<VulkanDeviceState> state, std::unique_ptr<Rhi::Buffer> storage,
			const Rhi::AccelerationStructureDesc& desc);
		~VulkanAccelerationStructure() override;

		std::uintptr_t GetNativeHandle() const override { return ToNativeHandle(structure); }

		const Rhi::AccelerationStructureDesc& GetDesc() const override { return desc; }

		std::uint64_t GetGpuAddress() const override { return address; }

	  private:
		std::shared_ptr<VulkanDeviceState> state;
		std::unique_ptr<Rhi::Buffer> storage;
		Rhi::AccelerationStructureDesc desc;
		VkAccelerationStructureKHR structure = VK_NULL_HANDLE;
		std::uint64_t address = 0;
	};

	class VulkanRayTracing final : public Rhi::RayTracingDevice
	{

	  public:
		using BufferFactory = std::function<std::unique_ptr<Rhi::Buffer>(const Rhi::BufferDesc&)>;

		VulkanRayTracing(std::shared_ptr<VulkanDeviceState> state, BufferFactory createBuffer);

		Rhi::RayTracingLimits GetRayTracingLimits() const override { return limits; }
		Rhi::AccelerationStructureSizes GetAccelerationStructureSizes(const Rhi::AccelerationStructureBuildInputs& inputs) const override;
		std::unique_ptr<Rhi::AccelerationStructure> CreateAccelerationStructure(const Rhi::AccelerationStructureDesc& desc) override;
		void BuildAccelerationStructures(Rhi::CommandList& commands, std::span<const Rhi::AccelerationStructureBuild> builds) override;

	  private:
		std::shared_ptr<VulkanDeviceState> state;
		BufferFactory createBuffer;
		Rhi::RayTracingLimits limits;
	};

} // namespace Swim::RhiVulkan
