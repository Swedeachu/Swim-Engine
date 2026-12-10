#pragma once
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphDefinition.h"
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphShape.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace Swim::Render::Internal
{

	// How one compiled shape runs on two queues (RenderGraphExecutor::SetAsyncCompute).
	//
	// The schedule and its barriers stay those of the serial order. Passes asking for
	// RenderGraphBuilder::AsyncCompute are gathered into runs, each run a list of them in
	// schedule order on the compute queue. A run starts once the graphics queue has finished
	// every graphics pass before it that touches its resources (its fork), and graphics waits
	// for it before the first later graphics pass that touches them (its join). The graphics
	// passes in between, which touch none of them (or only read what the run only reads, in the
	// same state), overlap it. "Touch" is by memory: transients sharing an allocation count as
	// one resource. Forks never go backwards from run to run, so no queue waits on work queued
	// behind its own wait.
	//
	// A barrier of an async pass is recorded on the compute queue when the resource's last
	// toucher was an async pass too and its old state is one a compute queue may name; its
	// earlier stages are then compute (the queue wait covers graphics). Every other one is
	// recorded on the graphics queue just before the run's fork, where the passes it orders
	// against have finished.
	struct GraphAsyncSegment
	{
		static constexpr std::uint32_t None = UINT32_MAX;

		bool Async = false;
		std::vector<std::uint32_t> Indices; // Schedule indices, in order.
		// Graphics segment: barriers recorded after its passes, before the forks it signals.
		std::vector<GraphBarrier> Handoff;
		std::uint32_t WaitRun = None;	 // Graphics: waits for this run (and so every earlier one) first.
		std::uint32_t SignalFork = None; // Graphics: signals this fork after its passes.
		std::uint32_t WaitFork = None;	 // Async: waits for this fork first.
		std::uint32_t Run = None;		 // Async: the run (signalled when done).
		bool Final = false;				 // The last graphics segment: final barriers, external signals.
	};

	struct GraphAsyncPlan
	{
		std::vector<GraphAsyncSegment> Segments; // Submission order.
		// By schedule index: the barriers an async pass records on the compute queue (empty for
		// graphics passes, which record their own).
		std::vector<std::vector<GraphBarrier>> AsyncBarriers;
		std::vector<bool> IsAsync; // By schedule index.
		std::uint32_t Runs = 0;
		std::uint32_t Forks = 0;
		std::uint32_t AsyncPasses = 0;
		std::uint32_t Overlapped = 0; // Graphics passes that run alongside a run.
	};

	// Null when no pass asking for async can overlap anything.
	std::shared_ptr<const GraphAsyncPlan> BuildGraphAsyncPlan(const GraphDefinition& definition, const GraphShape& shape);

} // namespace Swim::Render::Internal
