#pragma once

#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Commands/VulkanCommandPoolState.h"
#include "Engine/Systems/Renderer/RHI/Backends/Vulkan/Internal/VulkanNativeHandle.h"
#include "Engine/Systems/Renderer/RHI/RhiContracts.h"
#include "Engine/Systems/Renderer/RHI/RhiDescriptorBindings.h"

#include <volk.h>

#include <memory>
#include <stdexcept>

namespace Swim::RhiVulkan
{

	class VulkanGraphicsPipeline;
	class VulkanComputePipeline;
	struct VulkanPipelineLayoutState;
	class VulkanDescriptorTable;

	class VulkanCommandList final : public Rhi::CommandList
	{

	public:

		VulkanCommandList(std::shared_ptr<VulkanCommandPoolState> poolState, VkCommandBuffer commandBuffer)
			: poolState(std::move(poolState)), commandBuffer(commandBuffer)
		{
			SetVulkanObjectName(*this->poolState->DeviceState, VK_OBJECT_TYPE_COMMAND_BUFFER,
				ToNativeHandle(commandBuffer), "Swim command list");
		}

		~VulkanCommandList() override;

		std::uintptr_t GetNativeHandle() const override;

		void Begin() override;

		void End() override;

		void BeginDebugLabel(std::string_view name, const std::array<float, 4>& color = { 1, 1, 1, 1 }) override;

		void EndDebugLabel() override;

		void InsertDebugLabel(std::string_view name, const std::array<float, 4>& color = { 1, 1, 1, 1 }) override;

		void Transition(Rhi::Buffer& buffer, Rhi::ResourceState before, Rhi::ResourceState after) override;

		void Transition(Rhi::Texture& texture, Rhi::ResourceState before, Rhi::ResourceState after, const Rhi::TextureSubresourceRange& range) override;

		void Transitions(std::span<const BufferBarrier> buffers, std::span<const TextureBarrier> textures) override;

		void CopyBuffer(Rhi::Buffer& source, Rhi::Buffer& destination, const Rhi::BufferCopyRegion& region) override;

		void CopyTexture(Rhi::Texture& source, Rhi::Texture& destination, const Rhi::TextureCopyRegion& region) override;

		void CopyBufferToTexture(Rhi::Buffer& source, Rhi::Texture& destination, const Rhi::BufferTextureCopyRegion& region) override;

		void CopyTextureToBuffer(Rhi::Texture& source, Rhi::Buffer& destination, const Rhi::BufferTextureCopyRegion& region) override;

		void BeginRendering(const Rhi::RenderingDesc& desc) override;

		void EndRendering() override;

		void BindGraphicsPipeline(Rhi::GraphicsPipeline&) override;

		void BindComputePipeline(Rhi::ComputePipeline&) override;

		void BindDescriptorTable(std::uint32_t, Rhi::DescriptorTable&) override;

		void PushConstants(Rhi::ShaderStageMask stages, std::uint32_t offset, std::span<const std::byte> data) override;

		void SetViewport(const Rhi::Viewport& viewport) override;

		void SetScissor(const Rhi::ScissorRect& scissor) override;

		void BindVertexBuffer(std::uint32_t, Rhi::Buffer&, std::uint64_t) override;

		void BindIndexBuffer(Rhi::Buffer&, std::uint64_t, Rhi::IndexType) override;

		void Draw(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) override;

		void DrawIndexed(std::uint32_t, std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t) override;

		void DrawIndexedIndirect(Rhi::Buffer& arguments, std::uint64_t offset, std::uint32_t drawCount,
			std::uint32_t stride = sizeof(Rhi::DrawIndexedIndirectCommand)) override;

		void DrawIndexedIndirectCount(Rhi::Buffer& arguments, std::uint64_t offset, Rhi::Buffer& count, std::uint64_t countOffset,
			std::uint32_t maxDrawCount, std::uint32_t stride = sizeof(Rhi::DrawIndexedIndirectCommand)) override;

		void DrawIndirect(Rhi::Buffer& arguments, std::uint64_t offset, std::uint32_t drawCount,
			std::uint32_t stride = sizeof(Rhi::DrawIndirectCommand)) override;

		void DrawIndirectCount(Rhi::Buffer& arguments, std::uint64_t offset, Rhi::Buffer& count, std::uint64_t countOffset,
			std::uint32_t maxDrawCount, std::uint32_t stride = sizeof(Rhi::DrawIndirectCommand)) override;

		void Dispatch(std::uint32_t, std::uint32_t, std::uint32_t) override;

		void ResetQueries(Rhi::QueryPool&, std::uint32_t first, std::uint32_t count) override;

		void WriteTimestamp(Rhi::QueryPool&, std::uint32_t, Rhi::TimestampStage stage = Rhi::TimestampStage::End) override;

		// After native commands recorded outside this list (an upscaler's): the pipeline, tables,
		// push constants and vertex buffers are bound again before the next draw or dispatch.
		void ForgetNativeState();

		// VulkanRayTracing: records the builds between the barriers that order them.
		void BuildAccelerationStructures(std::span<const VkAccelerationStructureBuildGeometryInfoKHR> builds,
			std::span<const VkAccelerationStructureBuildRangeInfoKHR* const> ranges);

		VkCommandBuffer GetCommandBuffer() const
		{
			return commandBuffer;
		}

		std::uint32_t GetQueueFamilyIndex() const
		{
			return poolState->FamilyIndex;
		}

		const std::shared_ptr<VulkanDeviceState>& GetState() const
		{
			return poolState->DeviceState;
		}

		bool IsExecutable() const
		{
			return executable && generation == poolState->Generation;
		}

		void MarkSubmitted()
		{
			executable = false;
		}

	private:

		std::shared_ptr<VulkanCommandPoolState> poolState;
		VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
		void RequireRecording(bool outsideRendering = false) const;

		void RequireGraphicsQueue() const;

		void RequireComputeQueue() const;

		void RequireImageQueue() const;

		VkImageMemoryBarrier2 MakeImageBarrier(Rhi::Texture& texture, Rhi::ResourceState before, Rhi::ResourceState after,
			const Rhi::TextureSubresourceRange& range, Rhi::ShaderStageMask beforeStages = Rhi::ShaderStageMask::All,
			Rhi::ShaderStageMask afterStages = Rhi::ShaderStageMask::All) const;

		VkBufferMemoryBarrier2 MakeBufferBarrier(Rhi::Buffer& buffer, Rhi::ResourceState before, Rhi::ResourceState after,
			Rhi::ShaderStageMask beforeStages = Rhi::ShaderStageMask::All, Rhi::ShaderStageMask afterStages = Rhi::ShaderStageMask::All) const;

		// Graphics stages exist only on the graphics family: elsewhere every barrier keeps all stages.
		Rhi::ShaderStageMask BarrierStages(Rhi::ShaderStageMask stages) const;

		const VulkanPipelineLayoutState& RequireActivePipeline() const;

		std::uint64_t generation = UINT64_MAX;
		const VulkanGraphicsPipeline* graphicsPipeline = nullptr;
		const VulkanComputePipeline* computePipeline = nullptr;
		std::vector<Rhi::Format> renderingColors;
		Rhi::Format renderingDepth = Rhi::Format::Undefined;
		Rhi::SampleCount renderingSamples = Rhi::SampleCount::X1;
		std::uint64_t availableIndices = 0;
		bool viewportSet = false;
		bool scissorSet = false;
		void RequireDraw() const;

		void RequireIndirectDraw(const Rhi::Buffer& arguments, std::uint64_t offset, std::uint32_t drawCount, std::uint32_t stride) const;

		void RequireNonIndexedIndirectDraw(const Rhi::Buffer& arguments, std::uint64_t offset, std::uint32_t drawCount, std::uint32_t stride) const;

		void RequireDescriptorTables() const;

		void RequirePushConstants() const;

		std::vector<VkPushConstantRange> pushConstantRanges;
		std::vector<VkShaderStageFlags> initializedPushConstants;
		void RequireVertexBuffers(bool indexed, std::uint32_t elementCount, std::uint32_t instanceCount,
			std::uint32_t firstVertex, std::uint32_t firstInstance) const;

		struct VertexBufferBinding
		{
			std::uint32_t Slot = 0;
			std::uint64_t Offset = 0;
			std::uint64_t Bytes = 0;
		};
		std::vector<VertexBufferBinding> vertexBuffers;
		// Bound tables per bind point (Rhi::DescriptorBindingState: kept across compatible pipelines).
		Rhi::DescriptorBindingState graphicsTables;
		Rhi::DescriptorBindingState computeTables;

		std::uint32_t debugLabelDepth = 0;
		bool executable = false;
		bool recording = false;
		bool rendering = false;

	};

} // namespace Swim::RhiVulkan
