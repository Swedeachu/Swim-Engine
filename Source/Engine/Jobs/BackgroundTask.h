#pragma once

#include "Engine/Platform/Thread.h"

#include <atomic>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace Swim::Jobs
{

	// Work that takes longer than a frame, on a thread of its own, and its result. It is not a
	// JobSystem job: whoever waits for one of those, the renderer every frame too, helps out
	// by running others, and would be stuck in this one until it is done. The blocking lane is
	// for files.
	//
	// The work is given a flag to look at: once it is set, nobody wants the result any more.
	// Owned by one thread. Destroying it, or starting something else, stops it and waits.
	template <typename T> class BackgroundTask
	{

	  public:

		BackgroundTask() = default;

		~BackgroundTask() { Stop(); }

		BackgroundTask(const BackgroundTask&) = delete;

		BackgroundTask& operator=(const BackgroundTask&) = delete;

		// work(const std::atomic<bool>& cancelled) -> T
		template <typename Work> void Start(std::string name, Work work)
		{
			Stop();
			auto next = std::make_unique<State>();
			next->Thread = std::thread(
				[state = next.get(), name = std::move(name), work = std::move(work)]() mutable
				{
					Platform::SetCurrentThreadName(name);

					try
					{
						state->Result.emplace(work(std::as_const(state->Cancelled)));
					}
					catch (...)
					{
						state->Error = std::current_exception();
					}

					state->Done.store(true, std::memory_order_release);
				});
			running = std::move(next);
		}

		// Started, and the result not taken yet.
		bool IsActive() const { return running != nullptr; }

		bool IsReady() const { return running && running->Done.load(std::memory_order_acquire); }

		// Tells the work that nobody wants the result any more, without waiting: once it IsReady,
		// Stop (or the next Start) costs nothing.
		void Cancel()
		{
			if (running)
			{
				running->Cancelled = true;
			}
		}

		// The result, waiting for it if need be. What the work threw is thrown here.
		T Take()
		{
			if (!running)
			{
				throw std::logic_error("BackgroundTask: there is nothing to take.");
			}

			running->Thread.join();
			const auto finished = std::move(running);

			if (finished->Error)
			{
				std::rethrow_exception(finished->Error);
			}

			return std::move(*finished->Result);
		}

		void Stop()
		{
			if (running)
			{
				running->Cancelled = true;
				running->Thread.join();
				running.reset();
			}
		}

	  private:

		struct State
		{
			std::atomic<bool> Cancelled = false;
			std::atomic<bool> Done = false;
			std::optional<T> Result;
			std::exception_ptr Error;
			std::thread Thread;
		};

		std::unique_ptr<State> running;

	};

} // namespace Swim::Jobs
