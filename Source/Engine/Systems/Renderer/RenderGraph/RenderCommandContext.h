#pragma once
#include "Engine/Systems/Renderer/RenderGraph/GraphBufferRange.h"
#include "Engine/Systems/Renderer/RenderGraph/GraphHandle.h"
#include "Engine/Systems/Renderer/RHI/RhiContracts.h"

#include <vector>

namespace Swim::Render::Internal
{

	struct GraphExecutionState;
	struct GraphAsyncPlan;

}

namespace Swim::Render
{

	class RenderCommandContext
	{

	  public:

		RenderCommandContext(const RenderCommandContext&) = delete;

		RenderCommandContext& operator=(const RenderCommandContext&) = delete;

		Rhi::CommandList& Commands() const;

		Rhi::Device& Device() const;

		// Whole-allocation buffers only; staged upload/readback buffers throw.
		Rhi::Buffer& Get(GraphBuffer resource) const;

		// Any declared buffer, including staged suballocations (add Offset).
		GraphBufferRange GetRange(GraphBuffer resource) const;

		Rhi::Texture& Get(GraphTexture resource, Rhi::TextureSubresourceRange range = {}) const;

		Rhi::TextureView& CreateView(GraphTexture resource, const Rhi::TextureViewDesc& desc = {});

		// Device().CreateDescriptorTable, but while the graph keeps its shape the executor hands
		// back the table this pass created at the same point last time (its GPU use is over),
		// so a pass rewrites it instead of allocating one. Retain it as usual.
		std::unique_ptr<Rhi::DescriptorTable> CreateDescriptorTable(const Rhi::DescriptorTableDesc& desc);

		// Descriptors/views created during recording must survive GPU execution.
		// Returned references are valid until the executor's next Execute/Trim.
		Rhi::RhiObject& Retain(std::unique_ptr<Rhi::RhiObject> object);

	  private:

		friend class RenderGraphExecutor;

		RenderCommandContext(Internal::GraphExecutionState& state, std::uint32_t pass, Rhi::CommandList& commands)
			: state(state), pass(pass), commands(commands)
		{
		}

		Rhi::RhiObject& GetResource(std::uint64_t graph, std::uint32_t index, GraphKind kind, Rhi::TextureSubresourceRange range) const;

		Internal::GraphExecutionState& state;
		std::uint32_t pass;
		Rhi::CommandList& commands;
		std::uint32_t tables = 0;
		// The buffers this pass declared, by resource index (built on the first lookup).
		mutable std::vector<bool> declaredBuffers;
		mutable bool declaredBuilt = false;

	};

} // namespace Swim::Render
