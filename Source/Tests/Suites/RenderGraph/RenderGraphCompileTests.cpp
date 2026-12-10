#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Tests/Framework/Test.h"
#include "Tests/Fixtures/RhiFrameCapture.h"
#include <algorithm>
#include <string>
#include <tuple>

using namespace Swim;
using namespace Swim::Render;
using S = Rhi::ResourceState;
using Q = Rhi::QueueType;

namespace
{

	const auto noCommands = [](RenderCommandContext&)
	{
	};

	Rhi::BufferDesc BufferDesc()
	{
		return { 64, Rhi::BufferUsage::Storage | Rhi::BufferUsage::TransferSource | Rhi::BufferUsage::TransferDestination,
			Rhi::MemoryPreference::DeviceLocal, "data" };
	}

	Rhi::TextureDesc TextureDesc()
	{
		Rhi::TextureDesc d;
		d.Extent = { 16, 16, 1 };
		d.MipLevels = 2;
		d.ArrayLayers = 2;
		d.PixelFormat = Rhi::Format::RGBA8Unorm;
		d.Usage = Rhi::TextureUsage::Storage | Rhi::TextureUsage::Sampled | Rhi::TextureUsage::TransferDestination;
		return d;
	}

} // namespace

SWIM_TEST("RenderGraph.Compile", "RejectsReadBeforeWriteAndUninitializedExports")
{
	RenderGraph graph;
	auto buffer = graph.CreateBuffer(BufferDesc());
	graph.AddPass(
		"bad read", Q::Compute,
		[&](auto& b)
		{
			b.Read(buffer, S::ShaderRead);
			b.SideEffect();
		},
		noCommands);
	SWIM_CHECK_THROWS(graph.Compile(), std::invalid_argument);
	RenderGraph empty;
	empty.Export(empty.CreateBuffer(BufferDesc()), S::CopySource);
	SWIM_CHECK_THROWS(empty.Compile(), std::invalid_argument);
}

SWIM_TEST("RenderGraph.Compile", "RejectsCyclesEvenWhenPassesAreDead")
{
	RenderGraph graph;
	auto a = graph.AddPass(
		"a", Q::Graphics,
		[](auto&)
		{
		},
		noCommands);
	auto b = graph.AddPass(
		"b", Q::Graphics,
		[](auto&)
		{
		},
		noCommands);
	graph.AddDependency(a, b);
	graph.AddDependency(b, a);
	SWIM_CHECK_THROWS(graph.Compile(), std::invalid_argument);
	RenderGraph self;
	auto c = self.AddPass(
		"self", Q::Graphics,
		[](auto&)
		{
		},
		noCommands);
	self.AddDependency(c, c);
	SWIM_CHECK_THROWS(self.Compile(), std::invalid_argument);
}

SWIM_TEST("RenderGraph.Compile", "OrdersForwardDependenciesDeterministically")
{
	RenderGraph graph;
	auto a = graph.AddPass(
		"a", Q::Graphics,
		[](auto& b)
		{
			b.SideEffect();
		},
		noCommands);
	auto b = graph.AddPass(
		"b", Q::Graphics,
		[](auto& b)
		{
			b.SideEffect();
		},
		noCommands);
	auto c = graph.AddPass(
		"c", Q::Graphics,
		[](auto& b)
		{
			b.SideEffect();
		},
		noCommands);
	graph.AddDependency(a, c);
	auto compiled = graph.Compile();
	SWIM_REQUIRE_EQUAL(compiled.GetSchedule().size(), 3u);
	SWIM_CHECK_EQUAL(compiled.GetSchedule()[0].Pass, b.Index);
	SWIM_CHECK_EQUAL(compiled.GetSchedule()[1].Pass, c.Index);
	SWIM_CHECK_EQUAL(compiled.GetSchedule()[2].Pass, a.Index);
	SWIM_CHECK_EQUAL(compiled.Dump(), graph.Compile().Dump());
}

SWIM_TEST("RenderGraph.Compile", "CullsOverwrittenTransientWritesButKeepsDataAndExplicitDependencies")
{
	RenderGraph graph;
	auto buffer = graph.CreateBuffer(BufferDesc());
	graph.AddPass(
		"overwritten", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderWrite);
		},
		noCommands);
	auto prerequisite = graph.AddPass(
		"explicit", Q::Graphics,
		[](auto&)
		{
		},
		noCommands);
	auto producer = graph.AddPass(
		"producer", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderWrite);
			b.DependsOn(prerequisite);
		},
		noCommands);
	auto consumer = graph.AddPass(
		"consumer", Q::Compute,
		[&](auto& b)
		{
			b.Read(buffer, S::ShaderRead);
			b.SideEffect();
		},
		noCommands);
	auto plan = graph.Compile();
	SWIM_REQUIRE_EQUAL(plan.GetSchedule().size(), 3u);
	SWIM_CHECK_EQUAL(plan.GetSchedule()[0].Pass, prerequisite.Index);
	SWIM_CHECK_EQUAL(plan.GetSchedule()[1].Pass, producer.Index);
	SWIM_CHECK_EQUAL(plan.GetSchedule()[2].Pass, consumer.Index);
	SWIM_CHECK(plan.Dump().find("culled 0") != std::string::npos);
	SWIM_CHECK_EQUAL(plan.GetLifetimes()[buffer.Index].First, 1u);
	SWIM_CHECK_EQUAL(plan.GetLifetimes()[buffer.Index].Last, 2u);
}

SWIM_TEST("RenderGraph.Compile", "SynthesizesRAW_WAR_WAWAndSameStateStorageBarriers")
{
	RenderGraph graph;
	auto buffer = graph.CreateBuffer(BufferDesc());
	graph.AddPass(
		"write", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderRead | S::ShaderWrite);
			b.SideEffect();
		},
		noCommands);
	graph.AddPass(
		"rw", Q::Compute,
		[&](auto& b)
		{
			b.ReadWrite(buffer, S::ShaderRead | S::ShaderWrite);
			b.SideEffect();
		},
		noCommands);
	graph.AddPass(
		"read", Q::Compute,
		[&](auto& b)
		{
			b.Read(buffer, S::ShaderRead);
			b.SideEffect();
		},
		noCommands);
	graph.AddPass(
		"read again", Q::Compute,
		[&](auto& b)
		{
			b.Read(buffer, S::ShaderRead);
			b.SideEffect();
		},
		noCommands);
	graph.AddPass(
		"overwrite", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderWrite);
			b.SideEffect();
		},
		noCommands);
	graph.Export(buffer, S::CopySource);
	auto plan = graph.Compile();
	SWIM_REQUIRE_EQUAL(plan.GetSchedule().size(), 5u);
	const auto passes = plan.GetSchedule();
	SWIM_REQUIRE_EQUAL(passes[1].Barriers.size(), 1u);
	SWIM_CHECK_EQUAL(passes[1].Barriers[0].Before, S::ShaderRead | S::ShaderWrite);
	SWIM_CHECK_EQUAL(passes[1].Barriers[0].After, passes[1].Barriers[0].Before);
	SWIM_CHECK_EQUAL(passes[2].Barriers.size(), 1u);
	SWIM_CHECK(passes[3].Barriers.empty());
	SWIM_REQUIRE_EQUAL(passes[4].Barriers.size(), 1u);
	SWIM_CHECK_EQUAL(passes[4].Barriers[0].Before, S::ShaderRead);
	SWIM_REQUIRE_EQUAL(plan.GetFinalBarriers().size(), 1u);
	SWIM_CHECK_EQUAL(plan.GetFinalBarriers()[0].After, S::CopySource);
}

SWIM_TEST("RenderGraph.Compile", "TracksEachMipAndLayerAndRejectsPartialInitialization")
{
	RenderGraph graph;
	auto texture = graph.CreateTexture(TextureDesc());
	graph.AddPass(
		"mip1 layer0", Q::Compute,
		[&](auto& b)
		{
			b.Write(texture, S::ShaderWrite, { 1, 1, 0, 1 });
		},
		noCommands);
	graph.AddPass(
		"read other layer", Q::Compute,
		[&](auto& b)
		{
			b.Read(texture, S::ShaderRead, { 1, 1, 1, 1 });
			b.SideEffect();
		},
		noCommands);
	SWIM_CHECK_THROWS(graph.Compile(), std::invalid_argument);
	RenderGraph valid;
	auto t = valid.CreateTexture(TextureDesc());
	valid.AddPass(
		"write", Q::Compute,
		[&](auto& b)
		{
			b.Write(t, S::ShaderWrite, { 1, 1, 1, 1 });
		},
		noCommands);
	valid.AddPass(
		"storage read", Q::Compute,
		[&](auto& b)
		{
			b.Read(t, S::ShaderRead | S::ShaderWrite, { 1, 1, 1, 1 });
			b.SideEffect();
		},
		noCommands);
	auto plan = valid.Compile();
	SWIM_REQUIRE_EQUAL(plan.GetSchedule().size(), 2u);

	for (const auto& pass : plan.GetSchedule())
	{
		SWIM_REQUIRE_EQUAL(pass.Barriers.size(), 1u);
		SWIM_CHECK_EQUAL(pass.Barriers[0].Range.BaseMipLevel, 1u);
		SWIM_CHECK_EQUAL(pass.Barriers[0].Range.BaseArrayLayer, 1u);
	}

	valid.Export(t, S::ShaderRead);
	SWIM_CHECK_THROWS(valid.Compile(), std::invalid_argument);
}

SWIM_TEST("RenderGraph.Compile", "PoolsOnlyCompatibleNonoverlappingResourcesAndPinsExports")
{
	RenderGraph graph;
	auto a = graph.CreateBuffer(BufferDesc());
	auto b = graph.CreateBuffer(BufferDesc());
	auto c = graph.CreateBuffer(BufferDesc());
	const auto first = graph.AddPass(
		"a", Q::Compute,
		[&](auto& p)
		{
			p.Write(a, S::ShaderWrite);
			p.SideEffect();
		},
		noCommands);
	// After a (slots are only reused from one wave to a later one).
	graph.AddPass(
		"b", Q::Compute,
		[&](auto& p)
		{
			p.Write(b, S::ShaderWrite);
			p.DependsOn(first);
			p.SideEffect();
		},
		noCommands);
	graph.AddPass(
		"c", Q::Compute,
		[&](auto& p)
		{
			p.Write(c, S::ShaderWrite);
		},
		noCommands);
	graph.Export(b, S::ShaderRead);
	graph.Export(c, S::ShaderRead);
	auto plan = graph.Compile();
	SWIM_CHECK_EQUAL(plan.GetAllocationCount(), 2u);
	SWIM_CHECK_EQUAL(plan.GetLifetimes()[a.Index].Allocation, plan.GetLifetimes()[b.Index].Allocation);
	SWIM_CHECK(plan.GetLifetimes()[b.Index].Allocation != plan.GetLifetimes()[c.Index].Allocation);
	SWIM_CHECK_EQUAL(plan.GetLifetimes()[b.Index].Last, 3u);
	SWIM_CHECK_EQUAL(plan.GetSchedule()[2].Barriers[0].Before, S::ShaderWrite);
	SWIM_CHECK_EQUAL(plan.GetSchedule()[2].Barriers[0].After, S::ShaderWrite);
}

SWIM_TEST("RenderGraph.Compile", "PartialWritesToAnImportedTextureReturnToItsRestingState")
{
	Testing::MockDevice device;
	device.CreateTextures = true;
	auto texture = device.CreateTexture(TextureDesc());
	RenderGraph graph;
	auto imported = graph.ImportTexture(*texture, S::ShaderRead);
	graph.AddPass(
		"upload one layer's mip", Q::Transfer,
		[&](auto& b)
		{
			b.Write(imported, S::CopyDestination, { 0, 1, 1, 1 });
		},
		noCommands);
	auto plan = graph.Compile();
	SWIM_REQUIRE_EQUAL(plan.GetSchedule().size(), 1u); // Nothing reads it afterwards: still kept.
	const auto finals = plan.GetFinalBarriers();
	SWIM_CHECK(std::all_of(finals.begin(), finals.end(), [](const auto& f) { return f.After == S::ShaderRead; }));
	const auto back = std::find_if(finals.begin(), finals.end(), [](const auto& f) { return f.Before == S::CopyDestination; });
	SWIM_REQUIRE(back != finals.end());
	SWIM_CHECK_EQUAL(back->Range.BaseMipLevel, 0u);
	SWIM_CHECK_EQUAL(back->Range.BaseArrayLayer, 1u);
	SWIM_CHECK_EQUAL(std::count_if(finals.begin(), finals.end(), [](const auto& f) { return f.Before == S::CopyDestination; }), 1);
}

SWIM_TEST("RenderGraph.Compile", "ImportsPreserveContentsAndRestoreStateUnlessExported")
{
	Testing::MockDevice device;
	auto buffer = device.CreateBuffer(BufferDesc());
	RenderGraph graph;
	auto imported = graph.ImportBuffer(*buffer, S::CopySource);
	graph.AddPass(
		"read", Q::Compute,
		[&](auto& b)
		{
			b.Read(imported, S::ShaderRead);
			b.SideEffect();
		},
		noCommands);
	auto plan = graph.Compile();
	SWIM_CHECK_EQUAL(plan.GetSchedule()[0].Barriers[0].Before, S::CopySource);
	SWIM_CHECK_EQUAL(plan.GetFinalBarriers()[0].After, S::CopySource);
	SWIM_CHECK_THROWS(graph.ImportBuffer(*buffer, S::CopySource), std::invalid_argument);
	RenderGraph foreignOwner;
	SWIM_CHECK_THROWS(foreignOwner.ImportBuffer(*buffer, S::CopySource, Q::Transfer), std::invalid_argument);
	graph.Export(imported, S::ShaderRead);
	SWIM_CHECK_THROWS(graph.Export(imported, S::CopySource), std::invalid_argument);
}

SWIM_TEST("RenderGraph.Compile", "RejectsForeignHandlesOverlapsAndInvalidDeclarationsTransactionally")
{
	RenderGraph graph, other;
	auto a = graph.CreateBuffer(BufferDesc());
	auto foreign = other.CreateBuffer(BufferDesc());
	SWIM_CHECK_THROWS(graph.Export(foreign, S::ShaderRead), std::invalid_argument);
	SWIM_CHECK_THROWS(graph.AddPass(
						  "foreign", Q::Compute,
						  [&](auto& p)
						  {
							  p.Write(foreign, S::ShaderWrite);
						  },
						  noCommands),
		std::invalid_argument);
	SWIM_CHECK_THROWS(graph.AddPass(
						  "overlap", Q::Compute,
						  [&](auto& p)
						  {
							  p.Read(a, S::ShaderRead);
							  p.Write(a, S::ShaderWrite);
						  },
						  noCommands),
		std::invalid_argument);
	SWIM_CHECK_THROWS(graph.AddPass(
						  "invalid state", Q::Transfer,
						  [&](auto& p)
						  {
							  p.Write(a, S::ShaderWrite);
						  },
						  noCommands),
		std::invalid_argument);
	SWIM_CHECK_THROWS(graph.AddPass(
						  "invalid access", Q::Compute,
						  [&](auto& p)
						  {
							  p.Read(a, S::ShaderWrite);
						  },
						  noCommands),
		std::invalid_argument);
	SWIM_CHECK_THROWS(graph.AddPass(
						  "missing read access", Q::Compute,
						  [&](auto& p)
						  {
							  p.ReadWrite(a, S::ShaderWrite);
						  },
						  noCommands),
		std::invalid_argument);
	SWIM_CHECK_THROWS(graph.AddPass(
						  "missing usage", Q::Graphics,
						  [&](auto& p)
						  {
							  p.Read(a, S::VertexBuffer);
						  },
						  noCommands),
		std::invalid_argument);
	SWIM_CHECK(graph.Compile().GetSchedule().empty());
	auto texture = graph.CreateTexture(TextureDesc());
	SWIM_CHECK_THROWS(graph.AddPass(
						  "range", Q::Compute,
						  [&](auto& p)
						  {
							  p.Write(texture, S::ShaderWrite, { 2, 1, 0, 1 });
						  },
						  noCommands),
		std::invalid_argument);
	SWIM_CHECK_THROWS(graph.AddPass(
						  "zero", Q::Compute,
						  [&](auto& p)
						  {
							  p.Write(texture, S::ShaderWrite, { 0, 0, 0, 1 });
						  },
						  noCommands),
		std::invalid_argument);
}

SWIM_TEST("RenderGraph.Compile", "DoesNotPoolOverlappingOrIncompatibleResources")
{
	RenderGraph graph;
	auto a = graph.CreateBuffer(BufferDesc());
	auto b = graph.CreateBuffer(BufferDesc());
	auto different = BufferDesc();
	different.Size = 1024; // Another pooled size class.
	auto c = graph.CreateBuffer(different);
	graph.AddPass(
		"write both", Q::Compute,
		[&](auto& p)
		{
			p.Write(a, S::ShaderWrite);
			p.Write(b, S::ShaderWrite);
			p.SideEffect();
		},
		noCommands);
	graph.AddPass(
		"consume a", Q::Compute,
		[&](auto& p)
		{
			p.Read(a, S::ShaderRead);
			p.SideEffect();
		},
		noCommands);
	graph.AddPass(
		"different size", Q::Compute,
		[&](auto& p)
		{
			p.Write(c, S::ShaderWrite);
			p.SideEffect();
		},
		noCommands);
	auto plan = graph.Compile();
	SWIM_CHECK_EQUAL(plan.GetAllocationCount(), 3u);
	SWIM_CHECK(plan.GetLifetimes()[a.Index].Allocation != plan.GetLifetimes()[b.Index].Allocation);
	SWIM_CHECK(plan.GetLifetimes()[c.Index].Allocation != plan.GetLifetimes()[a.Index].Allocation);
}

SWIM_TEST("RenderGraph.Compile", "ImportedWritesAreSideEffectsAndUndefinedImportsNeedFinalState")
{
	Testing::MockDevice device;
	auto buffer = device.CreateBuffer(BufferDesc());
	RenderGraph graph;
	auto imported = graph.ImportBuffer(*buffer, S::Undefined);
	graph.AddPass(
		"persistent write", Q::Compute,
		[&](auto& p)
		{
			p.Write(imported, S::ShaderWrite);
		},
		noCommands);
	SWIM_CHECK_THROWS(graph.Compile(), std::invalid_argument);
	graph.Export(imported, S::ShaderRead);
	SWIM_CHECK_EQUAL(graph.Compile().GetSchedule().size(), 1u);
	RenderGraph restore;
	auto known = restore.ImportBuffer(*buffer, S::ShaderRead);
	restore.AddPass(
		"update", Q::Compute,
		[&](auto& p)
		{
			p.ReadWrite(known, S::ShaderRead | S::ShaderWrite);
		},
		noCommands);
	auto plan = restore.Compile();
	SWIM_REQUIRE_EQUAL(plan.GetSchedule().size(), 1u);
	SWIM_CHECK_EQUAL(plan.GetFinalBarriers()[0].After, S::ShaderRead);
}

SWIM_TEST("RenderGraph.Compile", "RejectsHazardContradictingExplicitOrder")
{
	RenderGraph graph;
	auto a = graph.CreateBuffer(BufferDesc());
	auto write = graph.AddPass(
		"writer", Q::Compute,
		[&](auto& p)
		{
			p.Write(a, S::ShaderWrite);
		},
		noCommands);
	auto read = graph.AddPass(
		"reader", Q::Compute,
		[&](auto& p)
		{
			p.Read(a, S::ShaderRead);
			p.SideEffect();
		},
		noCommands);
	graph.AddDependency(write, read);
	SWIM_CHECK_THROWS(graph.Compile(), std::invalid_argument);
}

SWIM_TEST("RenderGraph.Compile", "CompiledSnapshotOwnsNamesAndSurvivesGraphDestruction")
{
	CompiledRenderGraph plan;
	{
		RenderGraph graph;
		std::string name = "owned resource name";
		auto desc = BufferDesc();
		desc.DebugName = name;
		auto buffer = graph.CreateBuffer(desc);
		name.assign(100, 'x');
		graph.AddPass(
			std::string("owned pass"), Q::Compute,
			[&](auto& p)
			{
				p.Write(buffer, S::ShaderWrite);
			},
			noCommands);
		graph.Export(buffer, S::ShaderRead);
		plan = graph.Compile();
		graph.AddPass(
			"later mutation", Q::Graphics,
			[](auto& p)
			{
				p.SideEffect();
			},
			noCommands);
	}
	SWIM_CHECK_EQUAL(plan.GetSchedule().size(), 1u);
	SWIM_CHECK(plan.Dump().find("owned resource name") != std::string::npos);
	SWIM_CHECK(plan.Dump().find("owned pass") != std::string::npos);
	SWIM_CHECK(plan.Dump().find("later mutation") == std::string::npos);
}

SWIM_TEST("RenderGraph.Compile", "AnImportedArrayUsedWholeTakesOneFullRangeBarrierPerTransition")
{
	Testing::MockDevice device;
	device.CreateTextures = true;
	auto desc = TextureDesc();
	desc.ArrayLayers = 2048;
	desc.MipLevels = 5;
	auto texture = device.CreateTexture(desc);
	RenderGraph graph;
	auto imported = graph.ImportTexture(*texture, S::ShaderRead);
	auto target = graph.CreateBuffer(BufferDesc());
	graph.AddPass(
		"write the whole array", Q::Compute,
		[&](auto& b)
		{
			b.Write(imported, S::ShaderWrite);
		},
		noCommands);
	graph.AddPass(
		"read it", Q::Compute,
		[&](auto& b)
		{
			b.Read(imported, S::ShaderRead);
			b.Write(target, S::ShaderWrite);
		},
		noCommands);
	graph.Export(target, S::ShaderRead);
	auto plan = graph.Compile();
	const auto schedule = plan.GetSchedule();
	SWIM_REQUIRE_EQUAL(schedule.size(), 2u);
	SWIM_CHECK_EQUAL(schedule[1].Pass, 1u);

	for (const auto& scheduled : schedule)
	{
		const auto barrier = std::find_if(scheduled.Barriers.begin(), scheduled.Barriers.end(),
			[&](const auto& b) { return b.Range.ArrayLayerCount > 1 || b.Range.MipLevelCount > 1; });
		SWIM_REQUIRE(barrier != scheduled.Barriers.end());
		SWIM_CHECK_EQUAL(barrier->Range.BaseArrayLayer, 0u);
		SWIM_CHECK_EQUAL(barrier->Range.ArrayLayerCount, 2048u);
		SWIM_CHECK_EQUAL(barrier->Range.BaseMipLevel, 0u);
		SWIM_CHECK_EQUAL(barrier->Range.MipLevelCount, 5u);
	}
}

SWIM_TEST("RenderGraph.Compile", "IndependentChainsRunSideBySideWithOneBarrierBatchPerStep")
{
	// Two chains declared one after the other (a1 -> a2, b1 -> b2) run as a1, b1, a2, b2: each
	// step's barriers go out once, before its first pass, and the other pass runs right after.
	RenderGraph graph;
	auto a = graph.CreateBuffer(BufferDesc());
	auto b = graph.CreateBuffer(BufferDesc());
	auto aOut = graph.CreateBuffer(BufferDesc());
	auto bOut = graph.CreateBuffer(BufferDesc());

	for (const auto& [first, second, name] : { std::tuple{ a, aOut, std::string("a") }, std::tuple{ b, bOut, std::string("b") } })
	{
		graph.AddPass(
			name + "1", Q::Compute,
			[&](auto& builder)
			{
				builder.Write(first, S::ShaderWrite);
			},
			noCommands);
		graph.AddPass(
			name + "2", Q::Compute,
			[&](auto& builder)
			{
				builder.Read(first, S::ShaderRead);
				builder.Write(second, S::ShaderWrite);
			},
			noCommands);
	}

	graph.Export(aOut, S::ShaderRead);
	graph.Export(bOut, S::ShaderRead);
	auto plan = graph.Compile();
	const auto schedule = plan.GetSchedule();
	SWIM_REQUIRE_EQUAL(schedule.size(), 4u);
	SWIM_CHECK_EQUAL(schedule[0].Pass, 0u);
	SWIM_CHECK_EQUAL(schedule[1].Pass, 2u);
	SWIM_CHECK_EQUAL(schedule[2].Pass, 1u);
	SWIM_CHECK_EQUAL(schedule[3].Pass, 3u);
	SWIM_CHECK(!schedule[0].Barriers.empty());
	SWIM_CHECK(schedule[1].Barriers.empty());
	SWIM_CHECK(!schedule[2].Barriers.empty());
	SWIM_CHECK(schedule[3].Barriers.empty());
	// The second step: a and b to ShaderRead, aOut and bOut to ShaderWrite.
	SWIM_CHECK_EQUAL(schedule[2].Barriers.size(), 4u);
}

SWIM_TEST("RenderGraph.Compile", "BarriersNameTheShadersOnEachSide")
{
	using M = Rhi::ShaderStageMask;
	RenderGraph graph;
	auto buffer = graph.CreateBuffer(BufferDesc());
	Rhi::TextureDesc targetDesc;
	targetDesc.Extent = { 4, 4, 1 };
	targetDesc.PixelFormat = Rhi::Format::RGBA8Unorm;
	targetDesc.Usage = Rhi::TextureUsage::ColorAttachment;
	auto target = graph.CreateTexture(targetDesc);
	graph.AddPass(
		"write", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderWrite);
		},
		noCommands);
	auto computeRead = graph.AddPass(
		"compute read", Q::Compute,
		[&](auto& b)
		{
			b.Read(buffer, S::ShaderRead);
			b.SideEffect();
		},
		noCommands);
	auto draw = graph.AddPass(
		"draw", Q::Graphics,
		[&](auto& b)
		{
			b.Read(buffer, S::ShaderRead);
			b.Write(target, S::ColorAttachment);
			b.SideEffect();
		},
		noCommands);
	graph.AddDependency(computeRead, draw);
	graph.AddPass(
		"overwrite", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderWrite);
			b.SideEffect();
		},
		noCommands);
	SWIM_CHECK_EQUAL(GraphPassShaderStages(Q::Compute, false), M::Compute);
	SWIM_CHECK_EQUAL(GraphPassShaderStages(Q::Graphics, true), M::AllGraphics);
	SWIM_CHECK_EQUAL(GraphPassShaderStages(Q::Graphics, false), M::All);
	SWIM_CHECK_EQUAL(GraphPassShaderStages(Q::Transfer, false), M::None);
	const auto plan = graph.Compile();
	const auto passes = plan.GetSchedule();
	SWIM_REQUIRE_EQUAL(passes.size(), 4u);
	const auto barrierOf = [&](std::size_t position) -> const GraphBarrier*
	{
		for (const auto& barrier : passes[position].Barriers)
		{
			if (barrier.Resource == buffer.Index)
			{
				return &barrier;
			}
		}

		return nullptr;
	};
	// Write to read: from the compute writer to the compute reader, widened for the draw that
	// reads the same state after it (no barrier of its own).
	const auto* read = barrierOf(1);
	SWIM_REQUIRE(read != nullptr);
	SWIM_CHECK_EQUAL(read->BeforeStages, M::Compute);
	SWIM_CHECK_EQUAL(read->AfterStages, M::Compute | M::AllGraphics);
	SWIM_CHECK(barrierOf(2) == nullptr);
	// The overwrite waits for both readers.
	const auto* overwrite = barrierOf(3);
	SWIM_REQUIRE(overwrite != nullptr);
	SWIM_CHECK_EQUAL(overwrite->BeforeStages, M::Compute | M::AllGraphics);
	SWIM_CHECK_EQUAL(overwrite->AfterStages, M::Compute);
}

SWIM_TEST("RenderGraph.Compile", "GraphWrittenImportsSkipTheFirstUseBarrierAndLeaveEveryStageVisible")
{
	using M = Rhi::ShaderStageMask;
	Testing::MockDevice device;
	auto external = device.CreateBuffer(BufferDesc());

	for (const bool graphWrites : { false, true })
	{
		RenderGraph graph;
		auto buffer = graph.ImportBuffer(*external, S::ShaderRead);

		if (graphWrites)
		{
			graph.ImportWrittenByGraphsOnly(buffer);
		}

		graph.AddPass(
			"read", Q::Compute,
			[&](auto& b)
			{
				b.Read(buffer, S::ShaderRead);
				b.SideEffect();
			},
			noCommands);
		graph.AddPass(
			"write", Q::Compute,
			[&](auto& b)
			{
				b.ReadWrite(buffer, S::ShaderRead | S::ShaderWrite);
			},
			noCommands);
		graph.AddPass(
			"read again", Q::Compute,
			[&](auto& b)
			{
				b.Read(buffer, S::ShaderRead);
				b.SideEffect();
			},
			noCommands);
		const auto plan = graph.Compile();
		const auto passes = plan.GetSchedule();
		SWIM_REQUIRE_EQUAL(passes.size(), 3u);
		// The first read: a barrier only when something outside graphs may have written it.
		SWIM_CHECK_EQUAL(passes[0].Barriers.size(), graphWrites ? 0u : 1u);
		SWIM_REQUIRE_EQUAL(passes[2].Barriers.size(), 1u);
		// Returned to its import state with no hazard left: no final barrier, so the last one
		// leaves it visible to every stage when the next graph will not add its own.
		SWIM_CHECK(plan.GetFinalBarriers().empty());
		SWIM_CHECK_EQUAL(passes[2].Barriers[0].AfterStages, graphWrites ? M::All : M::Compute);
	}
}
