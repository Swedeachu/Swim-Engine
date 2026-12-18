#include "Engine/Systems/Renderer/RHI/Backends/D3D12/D3D12RayTracing.h"

#include "Engine/Systems/Renderer/RHI/Backends/D3D12/D3D12CommandList.h"
#include "Engine/Systems/Renderer/RHI/Backends/D3D12/Internal/D3D12Common.h"

#include <stdexcept>
#include <vector>

namespace Swim::RhiD3D12
{

	namespace
	{

		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS ToBuildFlags(Rhi::AccelerationStructureBuildFlags flags)
		{
			using F = Rhi::AccelerationStructureBuildFlags;
			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS native = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
			native |= Rhi::Has(flags, F::AllowUpdate) ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE
													  : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
			native |= Rhi::Has(flags, F::AllowCompaction) ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION
														  : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
			native |= Rhi::Has(flags, F::PreferFastTrace) ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE
														  : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
			native |= Rhi::Has(flags, F::PreferFastBuild) ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD
														  : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
			native |= Rhi::Has(flags, F::MinimizeMemory) ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_MINIMIZE_MEMORY
														 : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
			return native;
		}

		// The native inputs, with the geometry array they point at.
		struct NativeInputs
		{
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS Inputs{};
			std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> Geometry;

			explicit NativeInputs(const Rhi::AccelerationStructureBuildInputs& inputs, bool update = false)
			{
				Inputs.Flags = ToBuildFlags(inputs.Flags) |
					(update ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE);
				Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

				if (inputs.Type == Rhi::AccelerationStructureType::TopLevel)
				{
					Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
					Inputs.NumDescs = inputs.InstanceCount;
					Inputs.InstanceDescs = inputs.Instances
						? static_cast<const D3D12Buffer*>(inputs.Instances)->GetAddress() + inputs.InstanceOffset
						: 0;
					return;
				}

				Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
				Geometry.reserve(inputs.Triangles.size());

				for (const auto& triangles : inputs.Triangles)
				{
					D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
					geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
					geometry.Flags = triangles.Opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
					auto& native = geometry.Triangles;
					native.VertexFormat = ToDxgiFormat(triangles.VertexFormat);
					native.VertexCount = triangles.VertexCount;
					native.VertexBuffer.StrideInBytes = triangles.VertexStride;
					native.VertexBuffer.StartAddress =
						triangles.Vertices ? static_cast<const D3D12Buffer*>(triangles.Vertices)->GetAddress() + triangles.VertexOffset : 0;

					if (triangles.Indices)
					{
						native.IndexFormat = triangles.IndexFormat == Rhi::IndexType::Uint16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
						native.IndexCount = triangles.IndexCount;
						native.IndexBuffer = static_cast<const D3D12Buffer*>(triangles.Indices)->GetAddress() + triangles.IndexOffset;
					}

					Geometry.push_back(geometry);
				}

				Inputs.NumDescs = static_cast<UINT>(Geometry.size());
				Inputs.pGeometryDescs = Geometry.data();
			}

			NativeInputs(const NativeInputs&) = delete;
			NativeInputs& operator=(const NativeInputs&) = delete;
		};

	} // namespace

	D3D12AccelerationStructure::D3D12AccelerationStructure(std::shared_ptr<D3D12DeviceState> state, const Rhi::AccelerationStructureDesc& descValue)
		: desc(descValue)
	{
		if (desc.Size == 0)
		{
			throw std::invalid_argument("D3D12: acceleration structures need a nonzero size");
		}

		Rhi::BufferDesc bufferDesc{};
		bufferDesc.Size = desc.Size;
		bufferDesc.Usage = Rhi::BufferUsage::AccelerationStructureStorage | Rhi::BufferUsage::ShaderDeviceAddress;
		bufferDesc.DebugName = desc.DebugName;
		buffer = std::make_unique<D3D12Buffer>(std::move(state), bufferDesc);
		desc.DebugName = {};
	}

	Rhi::RayTracingLimits D3D12RayTracing::GetRayTracingLimits() const
	{
		Rhi::RayTracingLimits limits;
		limits.ScratchAlignment = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
		limits.MaxInstances = D3D12_RAYTRACING_MAX_INSTANCES_PER_TOP_LEVEL_ACCELERATION_STRUCTURE;
		limits.MaxPrimitives = D3D12_RAYTRACING_MAX_PRIMITIVES_PER_BOTTOM_LEVEL_ACCELERATION_STRUCTURE;
		return limits;
	}

	Rhi::AccelerationStructureSizes D3D12RayTracing::GetAccelerationStructureSizes(const Rhi::AccelerationStructureBuildInputs& inputs) const
	{
		const NativeInputs native(inputs);
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
		state->Device->GetRaytracingAccelerationStructurePrebuildInfo(&native.Inputs, &info);
		const auto align = [](std::uint64_t value) { return AlignUp64(value, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT); };
		return { align(info.ResultDataMaxSizeInBytes), align(info.ScratchDataSizeInBytes), align(info.UpdateScratchDataSizeInBytes) };
	}

	std::unique_ptr<Rhi::AccelerationStructure> D3D12RayTracing::CreateAccelerationStructure(const Rhi::AccelerationStructureDesc& desc)
	{
		return std::make_unique<D3D12AccelerationStructure>(state, desc);
	}

	void D3D12RayTracing::BuildAccelerationStructures(Rhi::CommandList& commands, std::span<const Rhi::AccelerationStructureBuild> builds)
	{
		if (builds.empty())
		{
			return;
		}

		std::vector<std::unique_ptr<NativeInputs>> inputs;
		std::vector<D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC> descs;
		inputs.reserve(builds.size());
		descs.reserve(builds.size());

		for (const auto& build : builds)
		{
			if (!build.Inputs || !build.Destination || !build.Scratch)
			{
				throw std::invalid_argument("D3D12: an acceleration structure build needs inputs, a destination and scratch");
			}

			inputs.push_back(std::make_unique<NativeInputs>(*build.Inputs, build.Source != nullptr));
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
			desc.Inputs = inputs.back()->Inputs;
			desc.DestAccelerationStructureData = build.Destination->GetGpuAddress();
			desc.SourceAccelerationStructureData = build.Source ? build.Source->GetGpuAddress() : 0;
			desc.ScratchAccelerationStructureData = static_cast<D3D12Buffer*>(build.Scratch)->GetAddress() + build.ScratchOffset;
			descs.push_back(desc);
		}

		static_cast<D3D12CommandList&>(commands).BuildAccelerationStructures(descs);
	}

	void D3D12CommandList::BuildAccelerationStructures(std::span<const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC> builds)
	{
		if (!recording || rendering)
		{
			throw std::logic_error("D3D12: acceleration structures are built while recording, outside rendering");
		}

		FlushCopies();
		ComPtr<ID3D12GraphicsCommandList4> list4;
		Check(list.As(&list4), "ID3D12GraphicsCommandList4", state.get());

		const auto global = [&](D3D12_BARRIER_SYNC syncBefore, D3D12_BARRIER_ACCESS accessBefore, D3D12_BARRIER_SYNC syncAfter,
								D3D12_BARRIER_ACCESS accessAfter)
		{
			if (list7)
			{
				D3D12_GLOBAL_BARRIER barrier{};
				barrier.SyncBefore = syncBefore;
				barrier.SyncAfter = syncAfter;
				barrier.AccessBefore = accessBefore;
				barrier.AccessAfter = accessAfter;
				D3D12_BARRIER_GROUP group{};
				group.Type = D3D12_BARRIER_TYPE_GLOBAL;
				group.NumBarriers = 1;
				group.pGlobalBarriers = &barrier;
				list7->Barrier(1, &group);
			}
			else
			{
				D3D12_RESOURCE_BARRIER barrier{};
				barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
				barrier.UAV.pResource = nullptr;
				list->ResourceBarrier(1, &barrier);
			}
		};

		constexpr auto asAccess = D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ |
			D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE | D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
		constexpr auto consumers = D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE | D3D12_BARRIER_SYNC_COMPUTE_SHADING |
			D3D12_BARRIER_SYNC_PIXEL_SHADING | D3D12_BARRIER_SYNC_RAYTRACING;
		// Earlier traces of a structure rebuilt here, and earlier builds sharing the scratch.
		global(consumers, asAccess, D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE, asAccess);

		for (const auto& build : builds)
		{
			list4->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
		}

		// Results readable by later builds and shaders; scratch reusable.
		global(D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE,
			D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE | D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, consumers, asAccess);
	}

} // namespace Swim::RhiD3D12
