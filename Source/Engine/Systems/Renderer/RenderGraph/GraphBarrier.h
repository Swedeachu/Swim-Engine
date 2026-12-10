#pragma once
#include "Engine/Systems/Renderer/RHI/RhiContracts.h"

namespace Swim::Render
{

	struct GraphBarrier
	{
		std::uint32_t Resource = 0;
		Rhi::ResourceState Before = Rhi::ResourceState::Undefined;
		Rhi::ResourceState After = Rhi::ResourceState::Undefined;
		Rhi::TextureSubresourceRange Range{};
		// The shaders that used the resource since its previous barrier, and those of the pass
		// this barrier is for (GraphPassShaderStages); All when unknown (imports, exports).
		Rhi::ShaderStageMask BeforeStages = Rhi::ShaderStageMask::All;
		Rhi::ShaderStageMask AfterStages = Rhi::ShaderStageMask::All;
	};

	// The shaders a pass may run, as its barriers name them: compute passes dispatch, graphics
	// passes with an attachment draw, transfer passes run none, and other graphics passes may
	// do either. The executor checks the pipelines each pass binds against this.
	Rhi::ShaderStageMask GraphPassShaderStages(Rhi::QueueType type, bool attachments);

} // namespace Swim::Render
