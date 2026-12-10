#pragma once
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphDefinition.h"

namespace Swim::Render
{

	class RenderGraphBuilder
	{

	  public:

		void Read(GraphBuffer resource, Rhi::ResourceState state);

		void Write(GraphBuffer resource, Rhi::ResourceState state);

		void ReadWrite(GraphBuffer resource, Rhi::ResourceState state);

		void Read(GraphTexture resource, Rhi::ResourceState state, Rhi::TextureSubresourceRange range = {});

		void Write(GraphTexture resource, Rhi::ResourceState state, Rhi::TextureSubresourceRange range = {});

		void ReadWrite(GraphTexture resource, Rhi::ResourceState state, Rhi::TextureSubresourceRange range = {});

		void DependsOn(GraphPass pass);

		void SideEffect();

		// The pass's callback may record on a job worker at the same time as other such
		// passes (RenderGraphExecutor::SetParallelRecording). It touches only what it captured
		// and its RenderCommandContext; it creates views and descriptor tables through the
		// context, not the device. Passes without it record one at a time.
		void ParallelRecording();

		// A compute pass that may run on the async compute queue, overlapping the graphics passes
		// that touch none of its resources (RenderGraphExecutor::SetAsyncCompute). The executor
		// decides: without a separate queue, or with nothing to overlap, it runs in order as
		// usual. It must declare everything it reads and writes (nothing reached only through
		// bindless tables may be written by the passes around it).
		void AsyncCompute();

	  private:

		friend class RenderGraph;

		RenderGraphBuilder(Internal::GraphDefinition& definition, Internal::GraphPassDefinition& pass) : definition(definition), pass(pass)
		{
		}

		void Use(std::uint64_t graph, std::uint32_t index, GraphKind kind, GraphAccess access, Rhi::ResourceState state,
			Rhi::TextureSubresourceRange range);

		Internal::GraphDefinition& definition;
		Internal::GraphPassDefinition& pass;

	};

} // namespace Swim::Render
