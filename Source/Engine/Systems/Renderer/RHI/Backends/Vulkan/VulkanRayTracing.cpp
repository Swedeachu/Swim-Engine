#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/VulkanRayTracing.h"

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Commands/VulkanCommandList.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanDeviceLoss.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanFormatUtils.h"

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace Swim::RhiVulkan
{

	namespace
	{

		VkBuildAccelerationStructureFlagsKHR ToBuildFlags(Rhi::AccelerationStructureBuildFlags flags)
		{
			using F = Rhi::AccelerationStructureBuildFlags;
			VkBuildAccelerationStructureFlagsKHR native = 0;
			native |= Rhi::Has(flags, F::AllowUpdate) ? VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR : 0;
			native |= Rhi::Has(flags, F::AllowCompaction) ? VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR : 0;
			native |= Rhi::Has(flags, F::PreferFastTrace) ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR : 0;
			native |= Rhi::Has(flags, F::PreferFastBuild) ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR : 0;
			native |= Rhi::Has(flags, F::MinimizeMemory) ? VK_BUILD_ACCELERATION_STRUCTURE_LOW_MEMORY_BIT_KHR : 0;
			return native;
		}

		std::uint64_t Address(const VulkanDeviceState& state, const Rhi::Buffer* buffer, std::uint64_t offset)
		{
			if (!buffer)
			{
				return 0;
			}

			VkBufferDeviceAddressInfo info{ VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO };
			info.buffer = FromNativeHandle<VkBuffer>(buffer->GetNativeHandle());
			return state.Dispatch.vkGetBufferDeviceAddress(state.Device.device, &info) + offset;
		}

		// The native build description, with the geometry and ranges it points at.
		struct NativeInputs
		{
			VkAccelerationStructureBuildGeometryInfoKHR Info{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
			std::vector<VkAccelerationStructureGeometryKHR> Geometry;
			std::vector<VkAccelerationStructureBuildRangeInfoKHR> Ranges;
			std::vector<std::uint32_t> Counts;

			NativeInputs(const VulkanDeviceState& state, const Rhi::AccelerationStructureBuildInputs& inputs, bool update = false)
			{
				Info.flags = ToBuildFlags(inputs.Flags);
				Info.mode = update ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;

				if (inputs.Type == Rhi::AccelerationStructureType::TopLevel)
				{
					Info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
					VkAccelerationStructureGeometryKHR geometry{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
					geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
					geometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
					geometry.geometry.instances.arrayOfPointers = VK_FALSE;
					geometry.geometry.instances.data.deviceAddress = Address(state, inputs.Instances, inputs.InstanceOffset);
					Geometry.push_back(geometry);
					Ranges.push_back({ inputs.InstanceCount, 0, 0, 0 });
					Counts.push_back(inputs.InstanceCount);
				}
				else
				{
					Info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;

					for (const auto& triangles : inputs.Triangles)
					{
						VkAccelerationStructureGeometryKHR geometry{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
						geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
						geometry.flags = triangles.Opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : 0;
						auto& native = geometry.geometry.triangles;
						native.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
						native.vertexFormat = ToVkFormat(triangles.VertexFormat);
						native.vertexData.deviceAddress = Address(state, triangles.Vertices, triangles.VertexOffset);
						native.vertexStride = triangles.VertexStride;
						native.maxVertex = triangles.VertexCount > 0 ? triangles.VertexCount - 1 : 0;
						const bool indexed = triangles.Indices != nullptr;
						native.indexType = !indexed ? VK_INDEX_TYPE_NONE_KHR
							: triangles.IndexFormat == Rhi::IndexType::Uint16 ? VK_INDEX_TYPE_UINT16
																			   : VK_INDEX_TYPE_UINT32;
						native.indexData.deviceAddress = Address(state, triangles.Indices, triangles.IndexOffset);
						const std::uint32_t primitives = (indexed ? triangles.IndexCount : triangles.VertexCount) / 3;
						Geometry.push_back(geometry);
						Ranges.push_back({ primitives, 0, 0, 0 });
						Counts.push_back(primitives);
					}
				}

				Info.geometryCount = static_cast<std::uint32_t>(Geometry.size());
				Info.pGeometries = Geometry.data();
			}

			NativeInputs(const NativeInputs&) = delete;
			NativeInputs& operator=(const NativeInputs&) = delete;
		};

	} // namespace

	VulkanAccelerationStructure::VulkanAccelerationStructure(
		std::shared_ptr<VulkanDeviceState> stateValue, std::unique_ptr<Rhi::Buffer> storageValue, const Rhi::AccelerationStructureDesc& descValue)
		: state(std::move(stateValue)), storage(std::move(storageValue)), desc(descValue)
	{
		desc.DebugName = {};
		VkAccelerationStructureCreateInfoKHR info{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR };
		info.buffer = FromNativeHandle<VkBuffer>(storage->GetNativeHandle());
		info.size = desc.Size;
		info.type = desc.Type == Rhi::AccelerationStructureType::TopLevel ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
																		 : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;

		if (CheckVulkanResult(*state, state->Dispatch.vkCreateAccelerationStructureKHR(state->Device.device, &info, nullptr, &structure),
				"vkCreateAccelerationStructureKHR") != VK_SUCCESS)
		{
			throw std::runtime_error("Vulkan: cannot create an acceleration structure");
		}

		VkAccelerationStructureDeviceAddressInfoKHR addressInfo{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR };
		addressInfo.accelerationStructure = structure;
		address = state->Dispatch.vkGetAccelerationStructureDeviceAddressKHR(state->Device.device, &addressInfo);
	}

	VulkanAccelerationStructure::~VulkanAccelerationStructure()
	{
		if (structure != VK_NULL_HANDLE)
		{
			// Frames in flight may trace it; its storage buffer is released after it.
			state->Deferred->Release(
				[device = state->Device.device, destroy = state->Dispatch.vkDestroyAccelerationStructureKHR, structure = structure]
				{
					destroy(device, structure, nullptr);
				});
		}
	}

	VulkanRayTracing::VulkanRayTracing(std::shared_ptr<VulkanDeviceState> stateValue, BufferFactory createBufferValue)
		: state(std::move(stateValue)), createBuffer(std::move(createBufferValue))
	{
		VkPhysicalDeviceAccelerationStructurePropertiesKHR properties{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR };
		VkPhysicalDeviceProperties2 properties2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
		properties2.pNext = &properties;
		state->Instance->Dispatch.vkGetPhysicalDeviceProperties2(state->Device.physical_device.physical_device, &properties2);
		limits.ScratchAlignment = std::max<std::uint64_t>(properties.minAccelerationStructureScratchOffsetAlignment, 256);
		limits.MaxInstances = static_cast<std::uint32_t>(std::min<std::uint64_t>(properties.maxInstanceCount, UINT32_MAX));
		limits.MaxPrimitives = static_cast<std::uint32_t>(std::min<std::uint64_t>(properties.maxPrimitiveCount, UINT32_MAX));
	}

	Rhi::AccelerationStructureSizes VulkanRayTracing::GetAccelerationStructureSizes(const Rhi::AccelerationStructureBuildInputs& inputs) const
	{
		const NativeInputs native(*state, inputs);
		VkAccelerationStructureBuildSizesInfoKHR sizes{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
		state->Dispatch.vkGetAccelerationStructureBuildSizesKHR(
			state->Device.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &native.Info, native.Counts.data(), &sizes);
		const auto align = [&](std::uint64_t value) { return (value + 255) & ~std::uint64_t(255); };
		return { align(sizes.accelerationStructureSize), align(sizes.buildScratchSize), align(sizes.updateScratchSize) };
	}

	std::unique_ptr<Rhi::AccelerationStructure> VulkanRayTracing::CreateAccelerationStructure(const Rhi::AccelerationStructureDesc& desc)
	{
		if (desc.Size == 0)
		{
			throw std::invalid_argument("Vulkan: acceleration structures need a nonzero size");
		}

		Rhi::BufferDesc bufferDesc{};
		bufferDesc.Size = desc.Size;
		bufferDesc.Usage = Rhi::BufferUsage::AccelerationStructureStorage | Rhi::BufferUsage::ShaderDeviceAddress;
		bufferDesc.DebugName = desc.DebugName;
		return std::make_unique<VulkanAccelerationStructure>(state, createBuffer(bufferDesc), desc);
	}

	void VulkanRayTracing::BuildAccelerationStructures(Rhi::CommandList& commands, std::span<const Rhi::AccelerationStructureBuild> builds)
	{
		if (builds.empty())
		{
			return;
		}

		std::vector<std::unique_ptr<NativeInputs>> inputs;
		std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
		std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> ranges;

		for (const auto& build : builds)
		{
			if (!build.Inputs || !build.Destination || !build.Scratch)
			{
				throw std::invalid_argument("Vulkan: an acceleration structure build needs inputs, a destination and scratch");
			}

			inputs.push_back(std::make_unique<NativeInputs>(*state, *build.Inputs, build.Source != nullptr));
			auto info = inputs.back()->Info;
			info.srcAccelerationStructure =
				build.Source ? FromNativeHandle<VkAccelerationStructureKHR>(build.Source->GetNativeHandle()) : VK_NULL_HANDLE;
			info.dstAccelerationStructure = FromNativeHandle<VkAccelerationStructureKHR>(build.Destination->GetNativeHandle());
			info.scratchData.deviceAddress = Address(*state, build.Scratch, build.ScratchOffset);
			infos.push_back(info);
			ranges.push_back(inputs.back()->Ranges.data());
		}

		static_cast<VulkanCommandList&>(commands).BuildAccelerationStructures(infos, ranges);
	}

	void VulkanCommandList::BuildAccelerationStructures(std::span<const VkAccelerationStructureBuildGeometryInfoKHR> builds,
		std::span<const VkAccelerationStructureBuildRangeInfoKHR* const> ranges)
	{
		RequireRecording(true);
		const auto barrier = [&](VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess)
		{
			VkMemoryBarrier2 memory{ VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
			memory.srcStageMask = srcStage;
			memory.srcAccessMask = srcAccess;
			memory.dstStageMask = dstStage;
			memory.dstAccessMask = dstAccess;
			VkDependencyInfo dependency{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
			dependency.memoryBarrierCount = 1;
			dependency.pMemoryBarriers = &memory;
			GetState()->Dispatch.vkCmdPipelineBarrier2(GetCommandBuffer(), &dependency);
		};

		// Inputs written by copies or shaders earlier are read by the builds (host writes are
		// visible from the submission on).
		barrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
			VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
			VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
			VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_2_SHADER_READ_BIT);
		GetState()->Dispatch.vkCmdBuildAccelerationStructuresKHR(
			GetCommandBuffer(), static_cast<std::uint32_t>(builds.size()), builds.data(), ranges.data());
		// Results readable by later builds and shaders; scratch reusable.
		barrier(VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
			VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
				VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
			VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
	}

} // namespace Swim::RhiVulkan
