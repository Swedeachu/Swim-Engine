#include "Engine/Systems/Renderer/RenderGraph/RenderGraphExecutor.h"

#include <chrono>
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphExecutionState.h"
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphValidation.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <exception>
#include <mutex>
#include <unordered_map>

namespace Swim::Render
{

	RenderGraphExecutor::RenderGraphExecutor(Rhi::Device& device, const RenderGraphExecutorDesc& desc)
		: state(std::make_unique<Internal::GraphExecutionState>(device, desc))
	{
		state->Timeline = std::shared_ptr<Rhi::Timeline>(device.CreateTimeline());
		state->CommandPool = device.CreateCommandPool(Rhi::QueueType::Graphics);

		if (!state->Timeline || !state->CommandPool)
		{
			throw std::runtime_error("RenderGraph could not create execution synchronization/command pool");
		}

		CreateInitialStaging();
	}

	RenderGraphExecutor::~RenderGraphExecutor()
	{
		try
		{
			Wait();
		}
		catch (...)
		{
			try
			{
				state->Device.GetQueue(Rhi::QueueType::Graphics).WaitIdle();
				state->Device.GetQueue(Rhi::QueueType::Compute).WaitIdle();
			}
			catch (...)
			{
			}
		}

		// Explicitly release recorded objects before their referenced allocations.
		state->SegmentLists.clear();
		state->Commands.reset();
		state->ExtraLists.clear();
		state->Retained.clear();
		state->Tables.clear();
		state->Queries.reset();
		state->AsyncQueries.reset();
		state->Views.clear();
		state->Pool.clear();
		state->ReadbackSlices.clear();
		state->Upload.reset();
		state->Readback.reset();
	}

	void RenderGraphExecutor::RecycleDescriptorTables(const CompiledRenderGraph& graph)
	{
		// The previous execution has completed (Wait): its tables can be rewritten. Keep them
		// while no pipeline layout has been destroyed (a new layout could reuse a cached one's
		// address); a table is only reused for the same layout and space, and passes write
		// every binding they use, so graphs of different shapes (frames alternating between a
		// few) share them too.
		const auto generation = state->Device.GetPipelineLayoutGeneration();
		const bool keep = generation != UINT64_MAX && generation == state->TablesLayoutGeneration;

		if (keep)
		{
			std::unordered_map<const Rhi::RhiObject*, std::size_t> retained;
			retained.reserve(state->Retained.size());

			for (std::size_t i = 0; i < state->Retained.size(); ++i)
			{
				retained.emplace(state->Retained[i].get(), i);
			}

			for (const auto& issued : state->IssuedTables)
			{
				const auto at = retained.find(issued.Table);

				if (at == retained.end() || !state->Retained[at->second])
				{
					continue;
				}

				auto& slot = state->Retained[at->second];
				auto* table = dynamic_cast<Rhi::DescriptorTable*>(slot.get());

				if (table && table->ReopenForWrites())
				{
					slot.release();
					state->Tables[{ issued.Layout, issued.Space }].push_back({ issued.Key, std::unique_ptr<Rhi::DescriptorTable>(table) });
				}
			}
		}
		else
		{
			state->Tables.clear();
		}

		state->IssuedTables.clear();
		state->TablesShape = graph.shape;
		state->TablesLayoutGeneration = generation;
	}

	std::size_t RenderGraphExecutor::GetCachedDescriptorTableCount() const
	{
		std::size_t count = 0;

		for (const auto& [slot, free] : state->Tables)
		{
			count += free.size();
		}

		return count;
	}

	void RenderGraphExecutor::Wait()
	{
		if (state->Recording)
		{
			throw std::logic_error("RenderGraph executor cannot be reentered from a pass");
		}

		if (state->Submitted && state->Timeline->GetCompletedValue() < state->Submitted && !state->Timeline->Wait(state->Submitted))
		{
			throw std::runtime_error("RenderGraph completion wait failed; resources have not been recycled");
		}
	}

	void RenderGraphExecutor::Trim()
	{
		Wait();

		ResetCommands();
		state->Retained.clear();
		state->IssuedTables.clear();
		state->Tables.clear();
		state->TablesShape.reset();
		state->Queries.reset();
		state->AsyncQueries.reset();
		state->Resources.clear();
		state->Views.clear();
		state->Pool.clear();
		state->Spare.clear();
		state->PoolShape.reset();
		state->Ranges.clear();
		state->ReadbackSlices.clear();
		state->Upload.reset();
		state->Readback.reset();

		state->Graph = {};
		state->HasResult = false;
	}

	std::size_t RenderGraphExecutor::GetPooledResourceCount() const
	{
		return state->Pool.size();
	}

	void RenderGraphExecutor::SetSpareLifetime(std::chrono::milliseconds lifetime)
	{
		state->SpareLifetime = lifetime;
	}

	std::size_t RenderGraphExecutor::GetSpareResourceCount() const
	{
		return state->Spare.size();
	}

	std::size_t RenderGraphExecutor::Reserve(const CompiledRenderGraph& graph)
	{
		if (!graph.shape || !graph.definition)
		{
			return 0;
		}

		std::vector<bool> claimedPool(state->Pool.size()), claimedSpare(state->Spare.size());
		std::vector<Internal::GraphPooledResource> created;
		const auto execution = state->Executions;

		for (auto r : graph.shape->Allocations)
		{
			const auto& desc = graph.definition->Resources[r];

			if (desc.Imported || desc.Staging != Internal::GraphStaging::None)
			{
				continue;
			}

			const auto claim = [&](auto& list, std::vector<bool>& claimed)
			{
				for (std::size_t i = 0; i < list.size(); ++i)
				{
					if (!claimed[i] && list[i].Object && Internal::Compatible(list[i].Description, desc))
					{
						claimed[i] = true;
						list[i].LastUsed = std::max(list[i].LastUsed, execution);
						list[i].LastUsedAt = std::chrono::steady_clock::now();
						return true;
					}
				}

				return false;
			};

			if (claim(state->Pool, claimedPool) || claim(state->Spare, claimedSpare))
			{
				continue;
			}

			Internal::GraphPooledResource entry;
			entry.Description = desc;
			entry.LastUsed = execution;
			entry.LastUsedAt = std::chrono::steady_clock::now();
			entry.Reserved = true;

			if (desc.Kind == GraphKind::Buffer)
			{
				auto creation = desc.Buffer;
				creation.Size = Internal::PooledBufferSize(creation.Size);
				creation.DebugName = desc.Name;
				entry.Object = state->Device.CreateBuffer(creation);
			}
			else
			{
				auto creation = desc.Texture;
				creation.DebugName = desc.Name;
				entry.Object = state->Device.CreateTexture(creation);
			}

			if (entry.Object)
			{
				created.push_back(std::move(entry));
			}
		}

		const auto count = created.size();

		for (auto& entry : created)
		{
			state->Spare.push_back(std::move(entry));
		}

		return count;
	}

	void RenderGraphExecutor::ResetCommands()
	{
		state->SegmentLists.clear();
		state->Commands.reset();
		state->ExtraLists.clear();
		state->CommandPool->Reset();

		for (auto& pool : state->ExtraPools)
		{
			pool->Reset();
		}

		for (auto& pool : state->AsyncPools)
		{
			pool->Reset();
		}
	}

	void RenderGraphExecutor::SetAsyncCompute(bool async)
	{
		if (state->Recording)
		{
			throw std::logic_error("RenderGraph async compute cannot change while recording");
		}

		state->AsyncEnabled = async;
	}

	bool RenderGraphExecutor::GetAsyncCompute() const
	{
		return state->AsyncEnabled;
	}

	const Internal::GraphAsyncPlan* RenderGraphExecutor::PlanAsync(const CompiledRenderGraph& graph)
	{
		auto& device = state->Device;

		if (!state->AsyncEnabled || !device.GetAdapterInfo().Capabilities.Queues.AsyncCompute ||
			&device.GetQueue(Rhi::QueueType::Compute) == &device.GetQueue(Rhi::QueueType::Graphics))
		{
			return nullptr;
		}

		if (state->AsyncShape != graph.shape)
		{
			state->AsyncPlan = Internal::BuildGraphAsyncPlan(*graph.definition, *graph.shape);
			state->AsyncShape = graph.shape;
		}

		if (!state->AsyncPlan)
		{
			return nullptr;
		}

		// Async passes write their timestamps into a pool of the compute queue's own (same slots);
		// without one (no compute timestamps) the frame runs in order.
		if (state->Queries && state->QueriesActive)
		{
			const auto needed = state->Queries->GetDesc().Count;

			if (!state->AsyncQueries || state->AsyncQueries->GetDesc().Count < needed)
			{
				state->AsyncQueries.reset();

				if (device.GetQueue(Rhi::QueueType::Compute).GetTimestampInfo().IsSupported())
				{
					state->AsyncQueries =
						device.CreateQueryPool({ Rhi::QueryType::Timestamp, needed, "RenderGraph async passes", Rhi::QueueType::Compute });
				}
			}

			if (!state->AsyncQueries)
			{
				return nullptr;
			}
		}

		if (!state->ForkTimeline)
		{
			state->ForkTimeline = device.CreateTimeline();
			state->AsyncTimeline = device.CreateTimeline();

			if (!state->ForkTimeline || !state->AsyncTimeline)
			{
				throw std::runtime_error("RenderGraph could not create async compute timelines");
			}
		}

		return state->AsyncPlan.get();
	}

	void RenderGraphExecutor::CollectTimings(const CompiledRenderGraph& graph, std::uint32_t runCount)
	{
		const auto count = graph.shape->Schedule.size();
		state->PassNanoseconds.assign(count, 0.0);
		lastTimings.Passes.resize(count); // Shrinking keeps the vector's capacity.

		for (std::uint32_t r = 0; r < runCount; ++r)
		{
			const auto& run = runTimings[r];
			lastTimings.Barriers += run.Barriers;

			for (std::size_t i = 0; i < run.Count; ++i)
			{
				const auto index = run.Indices[i];
				const auto& pass = run.Passes[i];
				state->PassNanoseconds[index] = pass.Nanoseconds.value_or(0.0);
				auto& out = lastTimings.Passes[index];
				out.Name.assign(pass.Name);
				out.Nanoseconds = pass.Nanoseconds;
				out.EndOffsetNanoseconds = pass.EndOffsetNanoseconds;
			}
		}

		state->TimingShape = graph.shape;
	}

	void RenderGraphExecutor::RecordAsyncPasses(const CompiledRenderGraph& graph, const Internal::GraphAsyncPlan& plan)
	{
		const auto& segments = plan.Segments;
		const auto& parallel = state->Parallel;
		const auto count = static_cast<std::uint32_t>(graph.shape->Schedule.size());
		const bool split = parallel.Run && parallel.MaxLists > 1;
		const bool timed = state->TimingShape == graph.shape && state->PassNanoseconds.size() == count;
		const auto cost = [&](std::uint32_t index)
		{
			return timed ? std::max(state->PassNanoseconds[index], 1000.0) : 1.0;
		};

		// Units: one list each. Graphics segments split for parallel recording by their share of
		// the recording cost, as PlanLists does for the whole schedule.
		struct Unit
		{
			std::uint32_t Segment = 0;
			std::uint32_t Begin = 0;
			std::uint32_t End = 0;
			bool Last = true;
		};
		std::vector<Unit> units;
		double total = 0.0;

		for (const auto& segment : segments)
		{
			for (const auto index : segment.Indices)
			{
				total += segment.Async ? 0.0 : cost(index);
			}
		}

		for (std::uint32_t s = 0; s < segments.size(); ++s)
		{
			const auto& segment = segments[s];
			const auto size = static_cast<std::uint32_t>(segment.Indices.size());
			std::uint32_t lists = 1;
			double segmentCost = 0.0;

			for (const auto index : segment.Indices)
			{
				segmentCost += cost(index);
			}

			if (split && !segment.Async && size >= 2 && total > 0.0)
			{
				lists = static_cast<std::uint32_t>(double(parallel.MaxLists) * segmentCost / total + 0.5);

				if (timed && parallel.MinListMilliseconds > 0.0)
				{
					lists = std::min(lists, static_cast<std::uint32_t>(segmentCost / (parallel.MinListMilliseconds * 1.0e6)));
				}

				lists = std::clamp(lists, 1u, size);
			}

			// Cut where the running cost crosses each list's share.
			std::uint32_t begin = 0;
			std::uint32_t made = 0;
			double running = 0.0;

			for (std::uint32_t i = 0; i < size && made + 1 < lists; ++i)
			{
				running += cost(segment.Indices[i]);

				if (running >= segmentCost * double(made + 1) / double(lists) && i + 1 < size)
				{
					units.push_back({ s, begin, i + 1, false });
					begin = i + 1;
					++made;
				}
			}

			units.push_back({ s, begin, size, true });
		}

		// Lists: the first unit (graphics) records into the executor's own list.
		std::uint32_t graphicsExtra = 0;
		std::uint32_t asyncLists = 0;

		for (std::size_t u = 1; u < units.size(); ++u)
		{
			(segments[units[u].Segment].Async ? asyncLists : graphicsExtra) += 1;
		}

		const auto pools = [&](std::vector<std::unique_ptr<Rhi::CommandPool>>& list, std::uint32_t needed, Rhi::QueueType type)
		{
			while (list.size() < needed)
			{
				auto pool = state->Device.CreateCommandPool(type);

				if (!pool)
				{
					throw std::runtime_error("RenderGraph command pool allocation failed");
				}

				list.push_back(std::move(pool));
			}
		};
		pools(state->ExtraPools, graphicsExtra, Rhi::QueueType::Graphics);
		pools(state->AsyncPools, asyncLists, Rhi::QueueType::Compute);

		std::vector<Rhi::CommandList*> lists(units.size(), nullptr);
		lists[0] = state->Commands.get();
		graphicsExtra = 0;
		asyncLists = 0;

		for (std::size_t u = 1; u < units.size(); ++u)
		{
			const bool async = segments[units[u].Segment].Async;
			auto list = (async ? state->AsyncPools[asyncLists++] : state->ExtraPools[graphicsExtra++])->CreateCommandList();

			if (!list)
			{
				throw std::runtime_error("RenderGraph command list allocation failed");
			}

			list->Begin();
			lists[u] = list.get();
			state->ExtraLists.push_back(std::move(list));
		}

		state->SegmentLists.clear();

		for (std::size_t u = 0; u < units.size(); ++u)
		{
			state->SegmentLists.push_back({ units[u].Segment, lists[u] });
		}

		auto& runs = runTimings;
		runs.resize(std::max(runs.size(), units.size()));

		for (auto& run : runs)
		{
			run.Barriers = 0.0;
			run.Count = 0;
		}

		std::uint32_t firstAsync = UINT32_MAX;

		for (std::uint32_t u = 0; u < units.size() && firstAsync == UINT32_MAX; ++u)
		{
			firstAsync = segments[units[u].Segment].Async ? u : firstAsync;
		}

		const auto record = [&](std::uint32_t u)
		{
			const auto& unit = units[u];
			const auto& segment = segments[unit.Segment];
			RunOptions options;
			options.ResetQueries = u == 0 || u == firstAsync;
			options.FinalBarriers = segment.Final && unit.Last;

			if (segment.Async)
			{
				options.Barriers = &plan.AsyncBarriers;
				options.Queries = state->AsyncQueries.get();
				options.Timestamps = state->AsyncQueries != nullptr;
			}
			else if (unit.Last)
			{
				options.After = segment.Handoff;
			}

			RecordRun(graph, *lists[u], std::span<const std::uint32_t>(segment.Indices).subspan(unit.Begin, unit.End - unit.Begin), options,
				runs[u]);

			if (u != 0)
			{
				lists[u]->End();
			}
		};

		const auto unitCount = static_cast<std::uint32_t>(units.size());

		if (split && unitCount > 1)
		{
			std::vector<std::exception_ptr> errors(unitCount);
			state->RecordingInParallel = true;

			try
			{
				parallel.Run(unitCount,
					[&](std::uint32_t u)
					{
						try
						{
							record(u);
						}
						catch (...)
						{
							errors[u] = std::current_exception();
						}
					});
			}
			catch (...)
			{
				state->RecordingInParallel = false;
				throw;
			}

			state->RecordingInParallel = false;

			for (const auto& error : errors)
			{
				if (error)
				{
					std::rethrow_exception(error);
				}
			}
		}
		else
		{
			for (std::uint32_t u = 0; u < unitCount; ++u)
			{
				record(u);
			}
		}

		CollectTimings(graph, unitCount);
		lastTimings.Lists = unitCount;
		lastTimings.AsyncPasses = plan.AsyncPasses;
		lastTimings.AsyncRuns = plan.Runs;
		lastTimings.Overlapped = plan.Overlapped;
	}

	Rhi::TimelinePoint RenderGraphExecutor::SubmitAsync(const Internal::GraphAsyncPlan& plan, const Rhi::SubmitDesc& synchronization)
	{
		const bool uploads = state->Upload && state->Upload->GetUsedBytes() != 0;
		const bool readbacks = state->Readback && state->Readback->GetUsedBytes() != 0;

		if (uploads)
		{
			state->Upload->Flush();
		}

		if (readbacks)
		{
			Rhi::ReadbackSubmission::Validate(*state->Readback);
		}

		auto& graphics = state->Device.GetQueue(Rhi::QueueType::Graphics);
		auto& compute = state->Device.GetQueue(Rhi::QueueType::Compute);
		bool firstGraphics = true;
		std::size_t at = 0;
		std::vector<Rhi::CommandList*> lists;
		std::vector<Rhi::TimelinePoint> waits;
		std::vector<Rhi::TimelinePoint> signals;

		for (std::uint32_t s = 0; s < plan.Segments.size(); ++s)
		{
			const auto& segment = plan.Segments[s];
			lists.clear();
			waits.clear();
			signals.clear();

			while (at < state->SegmentLists.size() && state->SegmentLists[at].Segment == s)
			{
				lists.push_back(state->SegmentLists[at++].List);
			}

			Rhi::SubmitDesc submit;

			if (segment.Async)
			{
				waits.push_back({ state->ForkTimeline.get(), state->ForkBase + segment.WaitFork + 1 });
				signals.push_back({ state->AsyncTimeline.get(), state->AsyncBase + segment.Run + 1 });
			}
			else
			{
				if (firstGraphics)
				{
					submit.WaitSemaphores = synchronization.WaitSemaphores;
					waits.insert(waits.end(), synchronization.WaitTimelines.begin(), synchronization.WaitTimelines.end());
					firstGraphics = false;
				}

				if (segment.WaitRun != Internal::GraphAsyncSegment::None)
				{
					waits.push_back({ state->AsyncTimeline.get(), state->AsyncBase + segment.WaitRun + 1 });
				}

				if (segment.SignalFork != Internal::GraphAsyncSegment::None)
				{
					signals.push_back({ state->ForkTimeline.get(), state->ForkBase + segment.SignalFork + 1 });
				}

				if (segment.Final)
				{
					signals.insert(signals.end(), synchronization.SignalTimelines.begin(), synchronization.SignalTimelines.end());
					signals.push_back({ state->Timeline.get(), state->Submitted + 1 });
					submit.SignalSemaphores = synchronization.SignalSemaphores;
					submit.CompletionFence = synchronization.CompletionFence;
				}
			}

			submit.CommandLists = lists;
			submit.WaitTimelines = waits;
			submit.SignalTimelines = signals;
			(segment.Async ? compute : graphics).Submit(submit);
		}

		state->ForkBase += plan.Forks;
		state->AsyncBase += plan.Runs;
		++state->Submitted;

		if (readbacks)
		{
			Rhi::ReadbackSubmission::Commit(*state->Readback, state->Timeline, state->Submitted);
		}

		return { state->Timeline.get(), state->Submitted };
	}

	void RenderGraphExecutor::SetParallelRecording(RenderGraphParallelRecording parallel)
	{
		if (state->Recording)
		{
			throw std::logic_error("RenderGraph parallel recording cannot change while recording");
		}

		state->Parallel = std::move(parallel);
	}

	const RenderGraphParallelRecording& RenderGraphExecutor::GetParallelRecording() const
	{
		return state->Parallel;
	}

	namespace
	{
		std::atomic<bool> stageBarriers{ true };
	} // namespace

	void SetRenderGraphStageBarriers(bool stages)
	{
		stageBarriers.store(stages, std::memory_order_relaxed);
	}

	void RenderGraphExecutor::RecordBarriers(Rhi::CommandList& commands, std::span<const GraphBarrier> barriers)
	{
		if (barriers.empty())
		{
			return;
		}

		// One dependency per pass instead of a barrier command per transition.
		thread_local std::vector<Rhi::CommandList::BufferBarrier> buffers;
		thread_local std::vector<Rhi::CommandList::TextureBarrier> textures;
		buffers.clear();
		textures.clear();
		const bool stages = stageBarriers.load(std::memory_order_relaxed);

		for (const auto& barrier : barriers)
		{
			const auto& r = state->Graph.definition->Resources[barrier.Resource];
			auto* resource = state->Resources[barrier.Resource];

			if (r.Kind == GraphKind::Buffer)
			{
				buffers.push_back({ static_cast<Rhi::Buffer*>(resource), barrier.Before, barrier.After,
					stages ? barrier.BeforeStages : Rhi::ShaderStageMask::All, stages ? barrier.AfterStages : Rhi::ShaderStageMask::All });
			}
			else
			{
				textures.push_back(
					{ static_cast<Rhi::Texture*>(resource), barrier.Before, barrier.After, barrier.Range,
						stages ? barrier.BeforeStages : Rhi::ShaderStageMask::All, stages ? barrier.AfterStages : Rhi::ShaderStageMask::All });
			}
		}

		commands.Transitions(buffers, textures);
	}

	void RenderGraphExecutor::ValidateExecute(const CompiledRenderGraph& graph, const Rhi::SubmitDesc& synchronization) const
	{
		if (!graph.definition || !synchronization.CommandLists.empty())
		{
			throw std::invalid_argument("RenderGraph requires a compiled graph and owns submitted command lists");
		}

		for (const auto& point : synchronization.SignalTimelines)
		{
			if (point.Semaphore == state->Timeline.get())
			{
				throw std::invalid_argument("RenderGraph owns its completion timeline");
			}
		}

		for (const auto& point : synchronization.WaitTimelines)
		{
			if (point.Semaphore == state->Timeline.get() && point.Value > state->Submitted)
			{
				throw std::invalid_argument("RenderGraph cannot wait for its own future submission");
			}
		}

		if (state->Submitted == UINT64_MAX)
		{
			throw std::overflow_error("RenderGraph timeline exhausted");
		}
	}

	void RenderGraphExecutor::AllocateResources(const CompiledRenderGraph& graph)
	{
		state->Graph = graph; // Own the immutable description and callbacks through completion.
		state->Resources.assign(graph.definition->Resources.size(), nullptr);

		std::vector<Internal::GraphPooledResource> nextPool;
		std::vector<Rhi::RhiObject*> slots;
		// Same shape as last time: the pool already holds this graph's transients, in order.
		const bool samePool = graph.shape == state->PoolShape;
		std::size_t pooled = 0;
		const auto execution = ++state->Executions;
		const auto now = std::chrono::steady_clock::now();

		std::erase_if(state->Views,
			[&](const auto& entry)
			{
				return entry.second.Used + 1 < execution;
			});

		for (auto r : graph.shape->Allocations)
		{
			const auto& desc = graph.definition->Resources[r];

			if (desc.Imported)
			{
				slots.push_back(desc.Imported);
				continue;
			}

			if (desc.Staging != Internal::GraphStaging::None)
			{
				slots.push_back(nullptr); // Bound to an arena suballocation by StageBuffers.
				continue;
			}

			if (samePool)
			{
				slots.push_back(state->Pool[pooled++].Object.get());
				continue;
			}

			const auto compatible = [&](const auto& pooled)
			{
				return pooled.Object && Internal::Compatible(pooled.Description, desc);
			};
			auto found = std::find_if(state->Pool.begin(), state->Pool.end(), compatible);
			auto spare = found == state->Pool.end() ? std::find_if(state->Spare.begin(), state->Spare.end(), compatible) : state->Spare.end();

			Internal::GraphPooledResource entry;
			entry.Description = desc;
			entry.LastUsed = execution;

			if (found != state->Pool.end())
			{
				entry.Object = std::move(found->Object);
			}
			else if (spare != state->Spare.end())
			{
				entry.Object = std::move(spare->Object);
			}
			else if (desc.Kind == GraphKind::Buffer)
			{
				auto creation = desc.Buffer;
				creation.Size = Internal::PooledBufferSize(creation.Size);
				creation.DebugName = desc.Name;
				entry.Object = state->Device.CreateBuffer(creation);
			}
			else
			{
				auto creation = desc.Texture;
				creation.DebugName = desc.Name;
				entry.Object = state->Device.CreateTexture(creation);
			}

			if (!entry.Object)
			{
				throw std::runtime_error("RenderGraph resource allocation failed: " + desc.Name);
			}

			slots.push_back(entry.Object.get());
			nextPool.push_back(std::move(entry));
		}

		if (!samePool)
		{
			// Old allocations this shape did not take become spares, stamped with their last use.
			std::erase_if(state->Spare,
				[](const auto& spare)
				{
					return !spare.Object;
				});

			for (auto& old : state->Pool)
			{
				if (old.Object)
				{
					old.LastUsed = execution - 1; // The pool always held the previous execution's shape.
					old.LastUsedAt = now;
					state->Spare.push_back(std::move(old));
				}
			}

			state->Pool = std::move(nextPool);
			state->PoolShape = graph.shape;
		}

		// Spares unused for SpareSeconds go (reserved ones stay until used), and the oldest beyond
		// SpareLimit (views first).
		const auto SpareSeconds = state->SpareLifetime;
		constexpr std::size_t SpareLimit = 256;
		std::stable_sort(state->Spare.begin(), state->Spare.end(),
			[](const auto& a, const auto& b)
			{
				return a.LastUsed > b.LastUsed;
			});
		std::size_t keep = 0;

		std::stable_partition(state->Spare.begin(), state->Spare.end(),
			[&](const auto& spare)
			{
				return spare.Reserved || now - spare.LastUsedAt <= SpareSeconds;
			});

		while (keep < state->Spare.size() && keep < SpareLimit &&
			(state->Spare[keep].Reserved || now - state->Spare[keep].LastUsedAt <= SpareSeconds))
		{
			++keep;
		}

		if (keep < state->Spare.size())
		{
			std::erase_if(state->Views,
				[&](const auto& entry)
				{
					return std::any_of(state->Spare.begin() + static_cast<std::ptrdiff_t>(keep), state->Spare.end(),
						[&](const auto& old)
						{
							return old.Object.get() == entry.first.Texture;
						});
				});
			state->Spare.resize(keep);
		}

		for (std::uint32_t r = 0; r < graph.shape->Lifetimes.size(); ++r)
		{
			if (graph.shape->Lifetimes[r].Allocation != GraphResourceLifetime::Unused)
			{
				state->Resources[r] = slots[graph.shape->Lifetimes[r].Allocation];
			}
		}
	}

	void RenderGraphExecutor::PrepareQueries(const CompiledRenderGraph& graph)
	{
		state->QueriesActive = timestampInterval != 0 && timestampExecutions++ % timestampInterval == 0;

		if (!state->QueriesActive)
		{
			// The pool is kept for the next sampled execution.
		}
		else if (graph.shape->Schedule.empty() || !state->Device.GetQueue(Rhi::QueueType::Graphics).GetTimestampInfo().IsSupported())
		{
			state->Queries.reset();
		}
		else
		{
			if (graph.shape->Schedule.size() > UINT32_MAX / 2)
			{
				throw std::overflow_error("RenderGraph timestamp count overflow");
			}

			const auto needed = static_cast<std::uint32_t>(graph.shape->Schedule.size() * 2);

			if (!state->Queries || state->Queries->GetDesc().Count < needed)
			{
				// Room to grow, so a frame with a few more passes does not recreate it.
				state->Queries = state->Device.CreateQueryPool({ Rhi::QueryType::Timestamp, needed + needed / 2 + 16, "RenderGraph passes" });
			}

			if (!state->Queries)
			{
				throw std::runtime_error("RenderGraph timestamp pool allocation failed");
			}
		}
	}

	std::vector<std::uint32_t> RenderGraphExecutor::PlanLists(const CompiledRenderGraph& graph) const
	{
		const auto& schedule = graph.shape->Schedule;
		const auto& parallel = state->Parallel;
		const auto count = static_cast<std::uint32_t>(schedule.size());

		if (!parallel.Run || parallel.MaxLists <= 1 || count < 2)
		{
			return { 0, count };
		}

		// Cost per pass: its recording time in the last execution of this shape (equal
		// before there is one).
		const bool timed = state->TimingShape == graph.shape && state->PassNanoseconds.size() == count;
		std::vector<double> cost(count, 1.0);
		double total = count;

		if (timed)
		{
			total = 0.0;

			for (std::uint32_t i = 0; i < count; ++i)
			{
				cost[i] = std::max(state->PassNanoseconds[i], 1000.0); // Labels, barriers, timestamps.
				total += cost[i];
			}
		}

		std::uint32_t lists = std::min(parallel.MaxLists, count);

		if (timed)
		{
			const double perList = std::max(parallel.MinListMilliseconds, 0.0) * 1.0e6;
			lists = perList > 0.0 ? std::min(lists, static_cast<std::uint32_t>(total / perList)) : lists;
		}

		if (lists <= 1)
		{
			return { 0, count };
		}

		// Cut where the running cost crosses each list's share.
		std::vector<std::uint32_t> cuts{ 0 };
		double running = 0.0;

		for (std::uint32_t i = 0; i < count && cuts.size() < lists; ++i)
		{
			running += cost[i];

			if (running >= total * double(cuts.size()) / double(lists) && i + 1 < count)
			{
				cuts.push_back(i + 1);
			}
		}

		cuts.push_back(count);
		return cuts;
	}

	void RenderGraphExecutor::RecordRun(const CompiledRenderGraph& graph, Rhi::CommandList& commands, std::span<const std::uint32_t> indices,
		const RunOptions& options, RunTimings& timings)
	{
		using Clock = std::chrono::steady_clock;
		const bool parallel = state->RecordingInParallel;
		const auto lockShared = [&]
		{
			return parallel ? std::unique_lock<std::mutex>(state->Mutex) : std::unique_lock<std::mutex>();
		};

		auto* queries = options.Queries ? options.Queries : state->Queries.get();
		const bool timestamps = options.Timestamps && queries && state->QueriesActive;

		if (options.ResetQueries && queries && state->QueriesActive)
		{
			auto lock = lockShared();
			commands.ResetQueries(*queries, 0, queries->GetDesc().Count);
		}

		for (const std::uint32_t index : indices)
		{
			const auto& scheduled = graph.shape->Schedule[index];
			const auto& pass = graph.definition->Passes[scheduled.Pass];
			commands.BeginDebugLabel(pass.Name);

			if (timestamps)
			{
				auto lock = lockShared();
				commands.WriteTimestamp(*queries, index * 2, Rhi::TimestampStage::Begin);
			}

			const auto barrierStart = Clock::now();
			RecordBarriers(commands, options.Barriers ? std::span<const GraphBarrier>((*options.Barriers)[index]) : std::span<const GraphBarrier>(scheduled.Barriers));
			commands.TakeBoundStages();
			const auto passStart = Clock::now();
			timings.Barriers += std::chrono::duration<double, std::milli>(passStart - barrierStart).count();
			RenderCommandContext context(*state, scheduled.Pass, commands);

			// A failing pass names itself: the frame's error otherwise says only what went wrong.
			try
			{
				if (parallel && !pass.ParallelRecording)
				{
					std::scoped_lock serial(state->SerialPasses);
					pass.Execute(context);
				}
				else
				{
					pass.Execute(context);
				}
			}
			catch (const std::invalid_argument& e)
			{
				throw std::invalid_argument("Pass '" + pass.Name + "': " + e.what());
			}
			catch (const std::out_of_range& e)
			{
				throw std::out_of_range("Pass '" + pass.Name + "': " + e.what());
			}
			catch (const std::logic_error& e)
			{
				throw std::logic_error("Pass '" + pass.Name + "': " + e.what());
			}
			catch (const std::runtime_error& e)
			{
				throw std::runtime_error("Pass '" + pass.Name + "': " + e.what());
			}

			if (timings.Count == timings.Passes.size())
			{
				timings.Passes.emplace_back();
				timings.Indices.emplace_back();
			}

			// The barriers name only the shaders the pass declared (GraphPassShaderStages): one that
			// binds another kind of pipeline would run unsynchronized.
			if (const auto bound = commands.TakeBoundStages(); bound != Rhi::ShaderStageMask::None)
			{
				const auto attachments = Rhi::ResourceState::ColorAttachment | Rhi::ResourceState::DepthStencilRead |
					Rhi::ResourceState::DepthStencilWrite;
				const bool draws = std::any_of(pass.Uses.begin(), pass.Uses.end(),
					[&](const Internal::GraphUse& use)
					{
						return Rhi::HasAny(use.State, attachments);
					});
				const auto declared = GraphPassShaderStages(pass.Type, draws);

				if (Rhi::EnumAnd(bound, declared) != bound)
				{
					throw std::logic_error("Pass '" + pass.Name + "' binds a " +
						(Rhi::EnumAnd(bound, Rhi::ShaderStageMask::Compute) != Rhi::ShaderStageMask::None &&
								Rhi::EnumAnd(declared, Rhi::ShaderStageMask::Compute) == Rhi::ShaderStageMask::None
							? std::string("compute")
							: std::string("graphics")) +
						" pipeline its declarations do not cover (a compute pass, or a graphics pass with attachments, "
						"runs only its own kind)");
				}
			}

			timings.Indices[timings.Count] = index;
			auto& timing = timings.Passes[timings.Count++];
			timing.Name.assign(pass.Name); // Reuses the string's capacity from earlier frames.
			timing.Nanoseconds = std::chrono::duration<double, std::nano>(Clock::now() - passStart).count();
			timing.EndOffsetNanoseconds.reset();

			if (timestamps)
			{
				auto lock = lockShared();
				commands.WriteTimestamp(*queries, index * 2 + 1, Rhi::TimestampStage::End);
			}

			commands.EndDebugLabel();
		}

		RecordBarriers(commands, options.After);

		if (options.FinalBarriers)
		{
			RecordBarriers(commands, graph.shape->FinalBarriers);
		}
	}

	void RenderGraphExecutor::RecordPasses(const CompiledRenderGraph& graph)
	{
		if (state->ActivePlan)
		{
			RecordAsyncPasses(graph, *state->ActivePlan);
			return;
		}

		const auto cuts = PlanLists(graph);
		const auto lists = static_cast<std::uint32_t>(cuts.size() - 1);
		auto& runs = runTimings;
		runs.resize(std::max<std::size_t>(runs.size(), lists));

		for (auto& run : runs)
		{
			run.Barriers = 0.0;
			run.Count = 0;
		}

		const auto count = static_cast<std::uint32_t>(graph.shape->Schedule.size());

		if (state->Order.size() != count)
		{
			state->Order.resize(count);

			for (std::uint32_t i = 0; i < count; ++i)
			{
				state->Order[i] = i;
			}
		}

		const auto span = [&](std::uint32_t i)
		{
			return std::span<const std::uint32_t>(state->Order).subspan(cuts[i], cuts[i + 1] - cuts[i]);
		};
		const auto options = [&](std::uint32_t i)
		{
			RunOptions o;
			o.ResetQueries = i == 0;
			o.FinalBarriers = i + 1 == lists;
			return o;
		};

		if (lists == 1)
		{
			RecordRun(graph, *state->Commands, span(0), options(0), runs[0]);
		}
		else
		{
			// One list per run, each from its own pool (pools are not shared across threads).
			while (state->ExtraPools.size() < lists - 1)
			{
				auto pool = state->Device.CreateCommandPool(Rhi::QueueType::Graphics);

				if (!pool)
				{
					throw std::runtime_error("RenderGraph command pool allocation failed");
				}

				state->ExtraPools.push_back(std::move(pool));
			}

			for (std::uint32_t i = 1; i < lists; ++i)
			{
				auto list = state->ExtraPools[i - 1]->CreateCommandList();

				if (!list)
				{
					throw std::runtime_error("RenderGraph command list allocation failed");
				}

				list->Begin();
				state->ExtraLists.push_back(std::move(list));
			}

			std::vector<std::exception_ptr> errors(lists);
			state->RecordingInParallel = true;

			try
			{
				state->Parallel.Run(lists,
					[&](std::uint32_t i)
					{
						try
						{
							auto& commands = i == 0 ? *state->Commands : *state->ExtraLists[i - 1];
							RecordRun(graph, commands, span(i), options(i), runs[i]);

							if (i != 0)
							{
								commands.End();
							}
						}
						catch (...)
						{
							errors[i] = std::current_exception();
						}
					});
			}
			catch (...)
			{
				state->RecordingInParallel = false;
				throw;
			}

			state->RecordingInParallel = false;

			for (const auto& error : errors)
			{
				if (error)
				{
					std::rethrow_exception(error);
				}
			}
		}

		CollectTimings(graph, lists);
		lastTimings.Lists = lists;
	}

	Rhi::TimelinePoint RenderGraphExecutor::SubmitRecorded(
		const Rhi::SubmitDesc& synchronization, std::chrono::steady_clock::time_point mark)
	{
		const bool uploads = state->Upload && state->Upload->GetUsedBytes() != 0;
		const bool readbacks = state->Readback && state->Readback->GetUsedBytes() != 0;

		if (uploads)
		{
			state->Upload->Flush();
		}

		if (readbacks)
		{
			Rhi::ReadbackSubmission::Validate(*state->Readback);
		}

		std::vector<Rhi::TimelinePoint> signals(synchronization.SignalTimelines.begin(), synchronization.SignalTimelines.end());
		signals.push_back({ state->Timeline.get(), state->Submitted + 1 });
		std::vector<Rhi::CommandList*> commands{ state->Commands.get() };

		for (const auto& list : state->ExtraLists)
		{
			commands.push_back(list.get());
		}

		auto submit = synchronization;
		submit.CommandLists = commands;
		submit.SignalTimelines = signals;
		state->Device.GetQueue(Rhi::QueueType::Graphics).Submit(submit);

		++state->Submitted;
		lastTimings.Submit = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - mark).count();

		if (readbacks)
		{
			Rhi::ReadbackSubmission::Commit(*state->Readback, state->Timeline, state->Submitted);
		}

		return { state->Timeline.get(), state->Submitted };
	}

	Rhi::TimelinePoint RenderGraphExecutor::Execute(const CompiledRenderGraph& graph, const Rhi::SubmitDesc& synchronization)
	{
		ValidateExecute(graph, synchronization);
		using Clock = std::chrono::steady_clock;
		const auto ms = [](Clock::time_point a, Clock::time_point b)
		{
			return std::chrono::duration<double, std::milli>(b - a).count();
		};
		{
			// Every field reset; the pass list keeps its entries (and their strings' storage), which
			// RecordPasses overwrites and trims to this frame's passes.
			auto passes = std::move(lastTimings.Passes);
			lastTimings = {};
			lastTimings.Passes = std::move(passes);
		}

		auto mark = Clock::now();
		Wait();
		lastTimings.Wait = ms(mark, Clock::now());
		mark = Clock::now();

		ResetCommands();
		RecycleDescriptorTables(graph);
		state->Retained.clear();
		// The timestamp pool is kept while it is large enough (it is reset in the command list).
		state->HasResult = false;
		lastTimings.Reset = ms(mark, Clock::now());
		mark = Clock::now();
		AllocateResources(graph);
		lastTimings.Allocate = ms(mark, Clock::now());
		mark = Clock::now();
		StageBuffers(graph); // Runs upload writers; failure leaves no published result.
		lastTimings.Stage = ms(mark, Clock::now());
		mark = Clock::now();
		PrepareQueries(graph);
		state->ActivePlan = PlanAsync(graph);
		lastTimings.Queries = ms(mark, Clock::now());
		mark = Clock::now();
		state->Commands = state->CommandPool->CreateCommandList();

		if (!state->Commands)
		{
			throw std::runtime_error("RenderGraph command list allocation failed");
		}

		state->Recording = true;

		try
		{
			state->Commands->Begin();
			RecordPasses(graph);
			state->Commands->End();
			lastTimings.Record = ms(mark, Clock::now());
			const auto submitStart = Clock::now();
			const auto point = state->ActivePlan ? SubmitAsync(*state->ActivePlan, synchronization) : SubmitRecorded(synchronization, submitStart);
			lastTimings.Submit = ms(submitStart, Clock::now());
			state->ResultPlan = state->ActivePlan ? state->AsyncPlan : nullptr;
			state->HasResult = true;
			state->Recording = false;
			return point;
		}
		catch (...)
		{
			state->Recording = false;
			throw;
		}
	}

	Rhi::RhiObject& RenderGraphExecutor::GetExport(std::uint64_t graph, std::uint32_t index, GraphKind kind) const
	{
		if (!state->HasResult || state->Recording)
		{
			throw std::logic_error("RenderGraph has no successful execution result");
		}

		const auto& r = Internal::RequireResource(*state->Graph.definition, graph, index, kind);

		if (!r.Exported)
		{
			throw std::invalid_argument("Only exported RenderGraph resources may escape a pass");
		}

		if (r.Staging != Internal::GraphStaging::None)
		{
			throw std::invalid_argument("Staged RenderGraph readbacks are read through TryReadback: " + r.Name);
		}

		return *state->Resources[index];
	}

	Rhi::Buffer& RenderGraphExecutor::GetExported(GraphBuffer r) const
	{
		return static_cast<Rhi::Buffer&>(GetExport(r.Graph, r.Index, GraphKind::Buffer));
	}

	Rhi::Texture& RenderGraphExecutor::GetExported(GraphTexture r) const
	{
		return static_cast<Rhi::Texture&>(GetExport(r.Graph, r.Index, GraphKind::Texture));
	}

	std::vector<GraphPassTiming> RenderGraphExecutor::ReadTimings()
	{
		Wait();

		if (!state->HasResult)
		{
			throw std::logic_error("RenderGraph has no successful execution result");
		}

		std::vector<GraphPassTiming> result;
		std::vector<Rhi::TimestampResult> ticks(state->Graph.shape->Schedule.size() * 2);

		const bool sampled = state->Queries && state->QueriesActive;
		const auto* plan = state->ResultPlan.get();
		const bool asyncSampled = sampled && plan && state->AsyncQueries;
		std::vector<Rhi::TimestampResult> asyncTicks;

		if (sampled && !plan && state->Queries->ReadTimestamps(0, ticks) != Rhi::QueryReadStatus::Ready)
		{
			throw std::runtime_error("RenderGraph timestamps unavailable after completion");
		}

		if (sampled && plan)
		{
			// Each pool holds only its own queue's passes: read every pass's pair from its pool.
			asyncTicks.resize(ticks.size());

			for (std::size_t i = 0; i < state->Graph.shape->Schedule.size(); ++i)
			{
				const bool async = i < plan->IsAsync.size() && plan->IsAsync[i];

				if (async && !asyncSampled)
				{
					continue;
				}

				auto* pool = async ? state->AsyncQueries.get() : state->Queries.get();
				auto& into = async ? asyncTicks : ticks;

				if (pool->ReadTimestamps(std::uint32_t(2 * i), std::span(into).subspan(2 * i, 2)) != Rhi::QueryReadStatus::Ready)
				{
					throw std::runtime_error("RenderGraph timestamps unavailable after completion");
				}
			}
		}

		for (std::size_t i = 0; i < state->Graph.shape->Schedule.size(); ++i)
		{
			GraphPassTiming timing{ state->Graph.definition->Passes[state->Graph.shape->Schedule[i].Pass].Name, {}, {} };
			const bool async = plan && i < plan->IsAsync.size() && plan->IsAsync[i];

			if (async && asyncSampled)
			{
				// Another queue's clock: its own duration, no offset into the graphics timeline.
				timing.Nanoseconds = state->AsyncQueries->GetTimestampInfo().ElapsedNanoseconds(asyncTicks[2 * i], asyncTicks[2 * i + 1]);
			}
			else if (sampled && !async)
			{
				const auto info = state->Queries->GetTimestampInfo();
				timing.Nanoseconds = info.ElapsedNanoseconds(ticks[2 * i], ticks[2 * i + 1]);
				if (!plan || plan->IsAsync.empty() || !plan->IsAsync[0])
				{
					timing.EndOffsetNanoseconds = info.ElapsedNanoseconds(ticks[0], ticks[2 * i + 1]);
				}
			}

			result.push_back(std::move(timing));
		}

		return result;
	}

} // namespace Swim::Render
