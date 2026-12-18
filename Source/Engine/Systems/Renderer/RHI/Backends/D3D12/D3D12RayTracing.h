#pragma once

#include "Engine/Systems/Renderer/RHI/Backends/D3D12/D3D12Objects.h"
#include "Engine/Systems/Renderer/RHI/RhiRayTracing.h"

#include <memory>

namespace Swim::RhiD3D12
{

	class D3D12AccelerationStructure final : public Rhi::AccelerationStructure
	{

	  public:
		D3D12AccelerationStructure(std::shared_ptr<D3D12DeviceState> state, const Rhi::AccelerationStructureDesc& desc);

		std::uintptr_t GetNativeHandle() const override { return buffer->GetNativeHandle(); }

		const Rhi::AccelerationStructureDesc& GetDesc() const override { return desc; }

		std::uint64_t GetGpuAddress() const override { return buffer->GetAddress(); }

		D3D12Buffer& GetBuffer() const { return *buffer; }

	  private:
		Rhi::AccelerationStructureDesc desc;
		std::unique_ptr<D3D12Buffer> buffer;
	};

	class D3D12RayTracing final : public Rhi::RayTracingDevice
	{

	  public:
		explicit D3D12RayTracing(std::shared_ptr<D3D12DeviceState> state) : state(std::move(state)) {}

		Rhi::RayTracingLimits GetRayTracingLimits() const override;
		Rhi::AccelerationStructureSizes GetAccelerationStructureSizes(const Rhi::AccelerationStructureBuildInputs& inputs) const override;
		std::unique_ptr<Rhi::AccelerationStructure> CreateAccelerationStructure(const Rhi::AccelerationStructureDesc& desc) override;
		void BuildAccelerationStructures(Rhi::CommandList& commands, std::span<const Rhi::AccelerationStructureBuild> builds) override;

	  private:
		std::shared_ptr<D3D12DeviceState> state;
	};

} // namespace Swim::RhiD3D12
