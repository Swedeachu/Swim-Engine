#pragma once
#include "Engine/Systems/Renderer/RenderGraph/CompiledRenderGraph.h"
#include "Engine/Systems/Renderer/RenderGraph/GraphPassTiming.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphExecutorDesc.h"
#include "Engine/Systems/Renderer/RHI/RhiReadbackArena.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"

#include <chrono>
#include <span>

namespace Swim::Render
{

	// One submission in flight per executor. Execute waits for its predecessor
	// before resetting commands, queries, views or pooled allocations. This is the
	// correctness baseline, not an async/frame-overlap scheduler. Device and imported
	// resources must outlive the executor; do not mutate them while it is in flight.
	// The executor owns one upload and one readback arena. Staged graph buffers are
	// suballocated after the predecessor wait, upload writers run before recording,
	// uploads are flushed before submission and readbacks are bound to the
	// submission's own completion value. No staging bytes are reused in flight.
	class RenderGraphExecutor
	{

	  public:

		explicit RenderGraphExecutor(Rhi::Device& device, const RenderGraphExecutorDesc& desc = {});

		~RenderGraphExecutor();

		RenderGraphExecutor(const RenderGraphExecutor&) = delete;

		RenderGraphExecutor& operator=(const RenderGraphExecutor&) = delete;

		// Owns CommandLists and its timeline. External binary/timeline waits and
		// signals (including WSI acquisition/presentation) and a fence are forwarded.
		Rhi::TimelinePoint Execute(const CompiledRenderGraph& graph, const Rhi::SubmitDesc& synchronization = {});

		// Descriptor tables kept for the next graph of the same shape (tests, diagnostics).
		std::size_t GetCachedDescriptorTableCount() const;

		void Wait();

		void Trim(); // Wait, then release pooled resources and invalidate results.

		Rhi::Buffer& GetExported(GraphBuffer resource) const;

		Rhi::Texture& GetExported(GraphTexture resource) const;

		// Nonblocking readback access for the latest successful execution. NotReady
		// until its completion value; spans remain valid until the next Execute/Trim.
		Rhi::ReadbackStatus TryGetReadback(GraphBuffer resource, std::span<const std::byte>& data);

		// Destination must match the readback size; untouched unless Ready.
		Rhi::ReadbackStatus TryReadback(GraphBuffer resource, std::span<std::byte> destination);

		std::uint64_t GetUploadCapacity() const;

		std::uint64_t GetReadbackCapacity() const;

		std::vector<GraphPassTiming> ReadTimings(); // Waits before reading query slots.

		// GPU pass timestamps on every Nth execution (1: every one, the default; 0: never). Two
		// timestamps per pass make some GPUs finish all earlier work before each one, so the
		// passes the graph lines up to overlap run one at a time again. An execution without
		// them reads back timings with no GPU values.
		void SetTimestampInterval(std::uint32_t interval) { timestampInterval = interval; }
		std::uint32_t GetTimestampInterval() const { return timestampInterval; }

		std::size_t GetPooledResourceCount() const;
		std::size_t GetSpareResourceCount() const; // Kept from recent shapes for switching back.
		// How long an unused spare is kept (default 20 s); reserved ones stay until first used.
		void SetSpareLifetime(std::chrono::milliseconds lifetime);

		// Creates, as spares, the transients of a graph that will execute later (a configuration
		// about to be switched to), so its first Execute creates nothing. Allocations already
		// pooled or spare are reused; nothing in use is touched, so no wait. Returns how many
		// it created.
		std::size_t Reserve(const CompiledRenderGraph& graph);

		// CPU time of the last Execute, by step, and each pass's recording callback (the
		// profiler's view of what recording a frame costs on the CPU).
		struct ExecuteTimings
		{
			double Wait = 0.0;		 // For the predecessor submission.
			double Reset = 0.0;		 // Command pool reset, descriptor table recycling.
			double Allocate = 0.0;	 // Transient resources from the pool (or new ones).
			double Stage = 0.0;		 // Upload writers into the staging arena.
			double Queries = 0.0;	 // Timestamp query pool.
			double Record = 0.0;	 // Every pass callback and barrier.
			double Barriers = 0.0;	 // Of Record: recording the graph's barriers.
			double Submit = 0.0;	 // Flush, queue submission.
			std::vector<GraphPassTiming> Passes; // CPU milliseconds per pass callback (Nanoseconds holds ns).
			std::uint32_t Lists = 1;			 // Command lists recorded (more than one: in parallel).
			std::uint32_t AsyncPasses = 0;		 // Passes recorded for the compute queue.
			std::uint32_t AsyncRuns = 0;		 // Compute submissions (each waits for a graphics fork).
			std::uint32_t Overlapped = 0;		 // Graphics passes free to run beside them.
		};

		const ExecuteTimings& GetLastExecuteTimings() const { return lastTimings; }

		// Off by default (one list on the calling thread). See RenderGraphParallelRecording.
		void SetParallelRecording(RenderGraphParallelRecording parallel);

		const RenderGraphParallelRecording& GetParallelRecording() const;

		// Off by default. On, and with a device that has a separate compute queue, passes marked
		// RenderGraphBuilder::AsyncCompute run on it beside the graphics passes that touch none of
		// their resources (see Internal/GraphAsyncPlan.h). The frame is then several submissions,
		// joined by timelines; its completion value still covers all of them.
		void SetAsyncCompute(bool async);

		bool GetAsyncCompute() const;

	  private:

		Rhi::RhiObject& GetExport(std::uint64_t graph, std::uint32_t index, GraphKind kind) const;

		void ValidateExecute(const CompiledRenderGraph& graph, const Rhi::SubmitDesc& synchronization) const;

		void AllocateResources(const CompiledRenderGraph& graph);

		void PrepareQueries(const CompiledRenderGraph& graph);

		struct RunTimings
		{
			double Barriers = 0.0;
			std::vector<GraphPassTiming> Passes; // The first Count are this frame's; the rest keep their capacity.
			std::vector<std::uint32_t> Indices;	 // Their schedule indices.
			std::size_t Count = 0;
		};

		// What a run records around its passes.
		struct RunOptions
		{
			bool ResetQueries = false;
			bool FinalBarriers = false;
			bool Timestamps = true;
			Rhi::QueryPool* Queries = nullptr; // Where timestamps go (null: the graphics pool).
			std::span<const GraphBarrier> After; // Recorded after the passes (async handoffs).
			const std::vector<std::vector<GraphBarrier>>* Barriers = nullptr; // By schedule index, instead of the schedule's.
		};

		std::vector<RunTimings> runTimings; // Reused every Execute: no per-pass allocation in steady state.

		// Schedule indices where each command list starts, then the schedule's end.
		std::vector<std::uint32_t> PlanLists(const CompiledRenderGraph& graph) const;

		void RecordRun(const CompiledRenderGraph& graph, Rhi::CommandList& commands, std::span<const std::uint32_t> indices,
			const RunOptions& options, RunTimings& timings);

		const Internal::GraphAsyncPlan* PlanAsync(const CompiledRenderGraph& graph);

		void RecordAsyncPasses(const CompiledRenderGraph& graph, const Internal::GraphAsyncPlan& plan);

		void CollectTimings(const CompiledRenderGraph& graph, std::uint32_t runs);

		Rhi::TimelinePoint SubmitAsync(const Internal::GraphAsyncPlan& plan, const Rhi::SubmitDesc& synchronization);

		void RecordPasses(const CompiledRenderGraph& graph);

		void ResetCommands();

		Rhi::TimelinePoint SubmitRecorded(const Rhi::SubmitDesc& synchronization, std::chrono::steady_clock::time_point mark);

		void RecordBarriers(Rhi::CommandList& commands, std::span<const GraphBarrier> barriers);

		void RecycleDescriptorTables(const CompiledRenderGraph& graph);

		void CreateInitialStaging();

		void StageBuffers(const CompiledRenderGraph& graph);

		const Rhi::ReadbackSlice& GetReadbackSlice(GraphBuffer resource) const;

		std::unique_ptr<Internal::GraphExecutionState> state;
		ExecuteTimings lastTimings;
		std::uint32_t timestampInterval = 1;
		std::uint64_t timestampExecutions = 0;

	};

} // namespace Swim::Render
