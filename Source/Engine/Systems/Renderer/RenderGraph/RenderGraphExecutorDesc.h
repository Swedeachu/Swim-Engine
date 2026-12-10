#pragma once
#include <cstdint>
#include <functional>

namespace Swim::Render
{

	// Initial staging reservations. Zero creates arenas lazily. The executor grows
	// an arena only between submissions, after waiting for its previous execution,
	// to the smallest power of two that holds the current graph's staged buffers.
	// Arenas never grow while bytes are in flight and never spill per allocation.
	struct RenderGraphExecutorDesc
	{
		std::uint64_t UploadCapacity = 0;
		std::uint64_t ReadbackCapacity = 0;
	};

	// Recording a graph on several threads (RenderGraphExecutor::SetParallelRecording): the
	// schedule is cut into runs of consecutive passes, balanced by each pass's recording time
	// in the last execution of the same shape, each run is recorded into its own command list
	// on Run's threads, and the lists are submitted in order in one submission. Passes marked
	// RenderGraphBuilder::ParallelRecording overlap; the rest record one at a time.
	struct RenderGraphParallelRecording
	{
		// Runs task(0) .. task(count - 1), possibly at once, and returns when all have finished
		// (a job system's parallel for). Empty: recording stays on the calling thread.
		std::function<void(std::uint32_t count, const std::function<void(std::uint32_t)>& task)> Run;
		std::uint32_t MaxLists = 1; // 1: one list, recorded on the calling thread.
		// A list per this much recording time at most (none of it when a graph records faster
		// than two of these).
		double MinListMilliseconds = 0.25;
	};

} // namespace Swim::Render
