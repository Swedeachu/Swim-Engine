#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphExecutor.h"
#include "Tests/Framework/Test.h"
#include "Tests/Fixtures/RhiFrameCapture.h"

using namespace Swim;
using namespace Swim::Render;
using S = Rhi::ResourceState;
using Q = Rhi::QueueType;

SWIM_TEST("RenderGraph.Execute", "WaitsBeforePoolingAndKeepsExportsUntilReuse")
{
	Testing::MockDevice device;
	RenderGraph graph;
	auto buffer = graph.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
	unsigned calls = 0;
	graph.AddPass(
		"compute", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderWrite);
		},
		[&](auto& c)
		{
			++calls;
			SWIM_CHECK_EQUAL(c.Get(buffer).GetDesc().Size, 256u); // Pooled sizes are rounded up to a size class.
		});
	graph.Export(buffer, S::ShaderRead);
	RenderGraphExecutor executor(device);
	auto plan = graph.Compile();
	auto first = executor.Execute(plan);
	auto* resource = &executor.GetExported(buffer);
	SWIM_CHECK_EQUAL(first.Value, 1u);
	SWIM_CHECK_EQUAL(device.LastTimeline->WaitCount, 0u);
	device.LastTimeline->FailWait = true;
	SWIM_CHECK_THROWS(executor.Execute(plan), std::runtime_error);
	SWIM_CHECK_EQUAL(calls, 1u);
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 1u);
	device.LastTimeline->FailWait = false;
	auto second = executor.Execute(plan);
	SWIM_CHECK_EQUAL(second.Value, 2u);
	SWIM_CHECK_EQUAL(&executor.GetExported(buffer), resource);
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 1u);
	SWIM_CHECK_EQUAL(calls, 2u);
	SWIM_CHECK_EQUAL(executor.GetPooledResourceCount(), 1u);
	auto timings = executor.ReadTimings();
	SWIM_REQUIRE_EQUAL(timings.size(), 1u);
	SWIM_CHECK_EQUAL(timings[0].Name, "compute");
	SWIM_CHECK(!timings[0].Nanoseconds);
	SWIM_CHECK(!timings[0].EndOffsetNanoseconds);
	executor.Trim();
	SWIM_CHECK_EQUAL(executor.GetPooledResourceCount(), 0u);
	SWIM_CHECK_THROWS(executor.GetExported(buffer), std::logic_error);
}

SWIM_TEST("RenderGraph.Execute", "FailedRecordOrSubmitDoesNotAdvanceCompletionAndCanRetry")
{
	Testing::MockDevice device;
	RenderGraph graph;
	auto buffer = graph.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
	bool fail = true;
	graph.AddPass(
		"failable", Q::Compute,
		[&](auto& b)
		{
			b.Write(buffer, S::ShaderWrite);
		},
		[&](auto&)
		{
			if (fail)
			{
				throw std::runtime_error("record failure");
			}

		});
	graph.Export(buffer, S::ShaderRead);
	RenderGraphExecutor executor(device);
	auto plan = graph.Compile();
	SWIM_CHECK_THROWS(executor.Execute(plan), std::runtime_error);
	SWIM_CHECK_EQUAL(device.queue.SubmitCount, 0u);
	fail = false;
	device.queue.FailSubmit = true;
	SWIM_CHECK_THROWS(executor.Execute(plan), std::runtime_error);
	SWIM_CHECK_THROWS(executor.GetExported(buffer), std::logic_error);
	device.queue.FailSubmit = false;
	SWIM_CHECK_EQUAL(executor.Execute(plan).Value, 1u);
	SWIM_CHECK_EQUAL(device.queue.SubmitCount, 1u);
}

SWIM_TEST("RenderGraph.Execute", "RejectsUndeclaredResourceAccessAndExecutorReentry")
{
	Testing::MockDevice device;
	RenderGraph graph;
	auto used = graph.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
	auto hidden = graph.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
	RenderGraphExecutor executor(device);
	graph.AddPass(
		"checks", Q::Compute,
		[&](auto& b)
		{
			b.Write(used, S::ShaderWrite);
		},
		[&](auto& c)
		{
			SWIM_CHECK_THROWS(c.Get(hidden), std::invalid_argument);
			SWIM_CHECK_THROWS(executor.Trim(), std::logic_error);
			SWIM_CHECK_THROWS(c.Retain(nullptr), std::invalid_argument);
		});
	graph.Export(used, S::ShaderRead);
	executor.Execute(graph.Compile());
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 1u);
	SWIM_CHECK_THROWS(executor.GetExported(hidden), std::invalid_argument);
}

SWIM_TEST("RenderGraph.Execute", "AllocationFailureIsRecoverableAndDeadWorkNeverExecutes")
{
	Testing::MockDevice device;
	RenderGraph graph;
	auto used = graph.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
	auto dead = graph.CreateBuffer({ 128, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
	graph.AddPass(
		"live", Q::Compute,
		[&](auto& b)
		{
			b.Write(used, S::ShaderWrite);
		},
		[](auto&)
		{
		});
	graph.AddPass(
		"dead", Q::Compute,
		[&](auto& b)
		{
			b.Write(dead, S::ShaderWrite);
		},
		[](auto&)
		{
			SWIM_FAIL("Culled pass executed");
		});
	graph.Export(used, S::ShaderRead);
	RenderGraphExecutor executor(device);
	device.FailBufferCreate = 1;
	SWIM_CHECK_THROWS(executor.Execute(graph.Compile()), std::runtime_error);
	device.FailBufferCreate = 0;
	executor.Execute(graph.Compile());
	SWIM_CHECK_EQUAL(executor.GetPooledResourceCount(), 1u);
	SWIM_CHECK_EQUAL(device.queue.SubmitCount, 1u);
}

SWIM_TEST("RenderGraph.Execute", "CompileCacheReusesAnUnchangedShapeAndInvalidatesOnChanges")
{
	Testing::MockDevice device;
	device.PipelineLayoutGeneration = 0;
	Testing::MockPipelineLayout layout;
	RenderGraphCompileCache cache;
	RenderGraphExecutor executor(device);
	Rhi::DescriptorTable* table = nullptr;

	const auto frame = [&](std::uint64_t size, bool extraPass)
	{
		RenderGraph graph;
		auto buffer = graph.CreateBuffer({ size, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
		graph.AddPass(
			"write", Q::Compute,
			[&](auto& b)
			{
				b.Write(buffer, S::ShaderWrite);
			},
			[&](auto& c)
			{
				auto created = c.CreateDescriptorTable({ &layout, 0, 0, "table" });
				SWIM_REQUIRE(created != nullptr);
				table = &static_cast<Rhi::DescriptorTable&>(c.Retain(std::move(created)));
			});

		if (extraPass)
		{
			graph.AddPass(
				"read", Q::Compute,
				[&](auto& b)
				{
					b.Read(buffer, S::ShaderRead);
					b.SideEffect();
				},
				[](auto&)
				{
				});
		}

		graph.Export(buffer, S::ShaderRead);
		auto compiled = graph.Compile(cache);
		executor.Execute(compiled);
		return compiled;
	};

	const auto first = frame(64, false);
	auto* firstTable = table;
	SWIM_CHECK_EQUAL(cache.GetMisses(), 1u);
	SWIM_CHECK_EQUAL(cache.GetHits(), 0u);

	// Same shape: no compile, same transient buffer, same descriptor table.
	const auto second = frame(64, false);
	SWIM_CHECK_EQUAL(cache.GetHits(), 1u);
	SWIM_CHECK(second.SharesShape(first));
	SWIM_CHECK_EQUAL(table, firstTable);
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 1u);
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 1u);
	frame(64, false);
	SWIM_CHECK_EQUAL(cache.GetHits(), 2u);
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 1u);

	// A resize changes the shape: compiled again and new allocations; descriptor tables
	// (same layout and space) are shared across shapes.
	SWIM_CHECK(cache.GetLastMissReason().empty());
	cache.SetExplainMisses(true); // Names what changed on each miss.
	const auto resized = frame(1024, false);
	SWIM_CHECK_EQUAL(cache.GetMisses(), 2u);
	SWIM_CHECK(cache.GetLastMissReason().find("buffer 0") != std::string::npos);
	SWIM_CHECK(!resized.SharesShape(first));
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 1u);
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 2u);
	frame(1024, false);
	SWIM_CHECK_EQUAL(cache.GetHits(), 3u);
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 1u);

	// A pass added changes it too; going back finds the earlier shape still cached.
	frame(1024, true);
	SWIM_CHECK_EQUAL(cache.GetMisses(), 3u);
	SWIM_CHECK(cache.GetLastMissReason().find("pass count") != std::string::npos);
	frame(1024, false);
	SWIM_CHECK_EQUAL(cache.GetMisses(), 3u);
	SWIM_CHECK_EQUAL(cache.GetHits(), 4u);
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 1u);

	// A destroyed pipeline layout drops the cached tables (a new one could reuse the address),
	// but the compiled shape stays valid.
	frame(1024, false);
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 1u);
	device.PipelineLayoutGeneration = 1;
	frame(1024, false);
	SWIM_CHECK_EQUAL(cache.GetHits(), 6u);
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 2u);
	frame(1024, false);
	SWIM_CHECK_EQUAL(device.DescriptorTableCreateCount, 2u);
	SWIM_CHECK_EQUAL(executor.GetCachedDescriptorTableCount(), 0u); // Handed back out to the last frame.
}

SWIM_TEST("RenderGraph.Execute", "ParallelRecordingSplitsTheScheduleIntoListsSubmittedInOrder")
{
	Testing::MockDevice device;
	RenderGraphExecutor executor(device);
	std::vector<const Rhi::CommandList*> listOf(6, nullptr);
	std::vector<int> order;

	const auto build = [&](bool fail)
	{
		RenderGraph graph;
		auto buffer = graph.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });

		for (int i = 0; i < 6; ++i)
		{
			graph.AddPass(
				"pass " + std::to_string(i), Q::Compute,
				[&, i](RenderGraphBuilder& b)
				{
					if (i == 0)
					{
						b.Write(buffer, S::ShaderWrite);
					}
					else
					{
						b.ReadWrite(buffer, S::ShaderRead | S::ShaderWrite);
					}

					b.SideEffect();

					if (i % 2 == 0)
					{
						b.ParallelRecording();
					}
				},
				[&, i, fail](RenderCommandContext& c)
				{
					listOf[i] = &c.Commands();
					order.push_back(i);

					if (fail && i == 4)
					{
						throw std::runtime_error("pass 4 failed");
					}
				});
		}

		return graph.Compile();
	};

	// Off by default: one list.
	executor.Execute(build(false));
	SWIM_CHECK_EQUAL(device.queue.LastCommandListCount, 1u);
	SWIM_CHECK_EQUAL(executor.GetLastExecuteTimings().Lists, 1u);

	// Three lists of two passes (no timings for a new shape yet: equal costs). The runs are
	// recorded last first, as workers may: each pass still lands in its own run's list.
	RenderGraphParallelRecording parallel;
	parallel.MaxLists = 3;
	parallel.MinListMilliseconds = 0.0;
	std::uint32_t runs = 0;
	parallel.Run = [&](std::uint32_t count, const std::function<void(std::uint32_t)>& task)
	{
		runs = count;

		for (std::uint32_t i = count; i-- > 0;)
		{
			task(i);
		}
	};
	executor.SetParallelRecording(parallel);
	order.clear();
	executor.Execute(build(false));
	SWIM_CHECK_EQUAL(runs, 3u);
	SWIM_CHECK_EQUAL(device.queue.LastCommandListCount, 3u);
	SWIM_CHECK_EQUAL(executor.GetLastExecuteTimings().Lists, 3u);
	SWIM_CHECK(order == (std::vector<int>{ 4, 5, 2, 3, 0, 1 }));
	SWIM_CHECK(listOf[0] == listOf[1]);
	SWIM_CHECK(listOf[2] == listOf[3]);
	SWIM_CHECK(listOf[4] == listOf[5]);
	SWIM_CHECK(listOf[0] != listOf[2] && listOf[2] != listOf[4]);
	const auto& passes = executor.GetLastExecuteTimings().Passes;
	SWIM_REQUIRE_EQUAL(passes.size(), std::size_t(6));
	SWIM_CHECK_EQUAL(passes[0].Name, std::string("pass 0"));
	SWIM_CHECK_EQUAL(passes[5].Name, std::string("pass 5"));

	// A pass that throws fails the execution; the executor records again afterwards.
	SWIM_CHECK_THROWS(executor.Execute(build(true)), std::runtime_error);
	executor.Execute(build(false));
	SWIM_CHECK_EQUAL(device.queue.LastCommandListCount, 3u);

	// Back to one list.
	parallel.MaxLists = 1;
	executor.SetParallelRecording(parallel);
	executor.Execute(build(false));
	SWIM_CHECK_EQUAL(device.queue.LastCommandListCount, 1u);
}

SWIM_TEST("RenderGraph.Execute", "SwitchingBackToARecentShapeReusesItsAllocations")
{
	Testing::MockDevice device;
	RenderGraphExecutor executor(device);
	const auto run = [&](std::uint64_t size)
	{
		RenderGraph graph;
		auto buffer = graph.CreateBuffer({ size, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
		graph.AddPass(
			"write", Q::Compute,
			[&](auto& b)
			{
				b.Write(buffer, S::ShaderWrite);
			},
			[](auto&)
			{
			});
		graph.Export(buffer, S::ShaderRead);
		executor.Execute(graph.Compile());
	};

	run(64);
	run(1 << 20); // A different configuration: its own allocation, the first one kept as a spare.
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 2u);
	SWIM_CHECK_EQUAL(executor.GetSpareResourceCount(), 1u);
	run(64); // Back again: nothing new is created.
	run(1 << 20);
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 2u);
	SWIM_CHECK_EQUAL(executor.GetPooledResourceCount(), 1u);

	executor.SetSpareLifetime(std::chrono::milliseconds(0));
	run(1 << 20);
	SWIM_CHECK_EQUAL(executor.GetSpareResourceCount(), 0u); // Unused spares age out.
	executor.Trim();
	SWIM_CHECK_EQUAL(executor.GetSpareResourceCount(), 0u);
}

SWIM_TEST("RenderGraph.Execute", "ReservedTransientsAreCreatedAheadAndTakenByTheFirstExecute")
{
	Testing::MockDevice device;
	RenderGraphExecutor executor(device);
	executor.SetSpareLifetime(std::chrono::milliseconds(0)); // Reserved spares stay regardless.
	const auto build = [&](std::uint64_t size)
	{
		auto graph = std::make_unique<RenderGraph>();
		auto buffer = graph->CreateBuffer({ size, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
		graph->AddPass(
			"write", Q::Compute,
			[&](auto& b)
			{
				b.Write(buffer, S::ShaderWrite);
			},
			[](auto&)
			{
			});
		graph->Export(buffer, S::ShaderRead);
		return graph;
	};

	auto small = build(64);
	executor.Execute(small->Compile());
	auto large = build(1 << 20);
	const auto plan = large->Compile();
	SWIM_CHECK_EQUAL(executor.Reserve(plan), 1u);
	SWIM_CHECK_EQUAL(executor.Reserve(plan), 0u); // Already there.
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 2u);
	executor.Execute(small->Compile()); // The reservation survives frames of the current shape.
	SWIM_CHECK_EQUAL(executor.GetSpareResourceCount(), 1u);
	executor.Execute(plan);
	SWIM_CHECK_EQUAL(device.BufferCreateCount, 2u);
}

SWIM_TEST("RenderGraph.Execute", "RejectsAPassThatBindsAPipelineItsBarriersDoNotCover")
{
	Testing::MockDevice device;
	device.CreateTextures = true;
	Testing::MockComputePipeline compute;
	Rhi::TextureDesc targetDesc;
	targetDesc.Extent = { 4, 4, 1 };
	targetDesc.PixelFormat = Rhi::Format::RGBA8Unorm;
	targetDesc.Usage = Rhi::TextureUsage::ColorAttachment;
	RenderGraphExecutor executor(device);

	for (const bool attachments : { false, true })
	{
		RenderGraph graph;
		auto target = graph.CreateTexture(targetDesc);
		auto buffer = graph.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, {} });
		graph.AddPass(
			"dispatch", Q::Graphics,
			[&](auto& b)
			{
				b.Write(buffer, S::ShaderWrite);

				if (attachments)
				{
					b.Write(target, S::ColorAttachment);
				}

				b.SideEffect();
			},
			[&](RenderCommandContext& c)
			{
				c.Commands().BindComputePipeline(compute);
			});

		if (attachments)
		{
			// A graphics pass with an attachment draws: its barriers name no compute stage.
			SWIM_CHECK_THROWS(executor.Execute(graph.Compile()), std::logic_error);
		}
		else
		{
			// Without one it may do either.
			executor.Execute(graph.Compile());
		}
	}
}
