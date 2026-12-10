#pragma once

// Debug builds only: flags a call into the renderer from the simulating (main) thread while
// a pipelined frame renders on its own thread (EngineConfig::PipelinedRendering), for the
// calls that are not staged (the mesh and material libraries, features and their settings,
// scene viewports, the glint, sky cube map and overlay are). Such a call races the render; send it through RenderServices::DeferRender instead.
// Each call site is reported once. Release builds compile every check to nothing.

#if !defined(NDEBUG)
#include "Engine/Logging/Log.h"

#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#endif

namespace Engine::PipelineCheck
{

#if !defined(NDEBUG)

	struct State
	{
		std::atomic<bool> Simulating{ false };
		std::atomic<std::thread::id> Thread{};
		std::mutex Mutex;
		std::set<std::string> Reported;
	};

	inline State& Get()
	{
		static State state;
		return state;
	}

	// The engine marks the simulation running beside a render (on the calling thread).
	inline void SetSimulating(bool simulating)
	{
		auto& state = Get();
		state.Thread.store(std::this_thread::get_id(), std::memory_order_relaxed);
		state.Simulating.store(simulating, std::memory_order_release);
	}

	inline void Check(const char* what)
	{
		auto& state = Get();

		if (!state.Simulating.load(std::memory_order_acquire) || state.Thread.load(std::memory_order_relaxed) != std::this_thread::get_id())
		{
			return;
		}

		std::scoped_lock lock(state.Mutex);

		if (state.Reported.insert(what).second)
		{
			Logging::Write(Logging::Level::Error, std::string("[Render] ") + what +
				" called while a pipelined frame renders; use RenderServices::DeferRender (reported once)");
		}
	}

#else

	inline void SetSimulating(bool) {}

	inline void Check(const char*) {}

#endif

} // namespace Engine::PipelineCheck
