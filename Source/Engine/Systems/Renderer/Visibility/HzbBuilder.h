#pragma once
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Engine/Systems/Renderer/Visibility/HzbGraphResources.h"

#include <cstdint>
#include <string>

namespace Swim::Render
{

	// Descriptor contract of Shaders/Slang/GpuScene/HzbReduce.slang.
	struct HzbBindings
	{
		static constexpr std::uint32_t Source = 0;			// Texture2D<float>: the depth, or the previous mip.
		static constexpr std::uint32_t Destination = 1;		// RWTexture2D<float> (r32f): the mip being written.
		static constexpr std::uint32_t Next = 2;			 // RWTexture2D<float> (r32f): the second mip of the run.
		static constexpr std::uint32_t Next2 = 3;			 // RWTexture2D<float> (r32f): the third.
		static constexpr std::uint32_t Next3 = 4;			 // RWTexture2D<float> (r32f): the fourth.
		static constexpr std::uint32_t MipsPerDispatch = 4;	 // Destination, Next, Next2, Next3.
		static constexpr std::uint32_t ThreadGroupSize = 16; // 16x16 threads, one per texel of the run's first mip.
		// Source width, height, farthest-is-max, mip count, then the run's widths and heights (uint4 each).
		static constexpr std::uint32_t PushConstantBytes = 48;
	};

	struct HzbBuilderDesc
	{
		Rhi::ComputePipeline* ReducePipeline = nullptr;
		Rhi::PipelineLayout* Layout = nullptr;
		std::uint32_t Space = 0;
		std::string DebugName = "HZB";
	};

	// Hierarchical depth (item 50): reduces a depth texture into a transient R32Float
	// mip chain whose texels keep the farthest depth of their footprint, one compute
	// pass per run of up to four mips (HzbBindings::MipsPerDispatch), all graph-scheduled. The depth must be sampleable (D32Float with
	// TextureUsage::Sampled, or an R32Float copy). HzbReference is the CPU definition.
	class HzbBuilder
	{

	  public:

		explicit HzbBuilder(HzbBuilderDesc desc);

		HzbGraphResources Record(RenderGraph& graph, GraphTexture depth, DepthConvention convention = CanonicalDepthConvention) const;

	  private:

		Rhi::ComputePipeline* pipeline;
		Rhi::PipelineLayout* layout;
		std::uint32_t space;
		std::string name;

	};

} // namespace Swim::Render
