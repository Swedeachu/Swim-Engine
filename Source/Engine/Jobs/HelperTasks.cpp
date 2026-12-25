#include "Engine/Jobs/HelperTasks.h"

#include "Engine/Platform/Thread.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace Swim::Jobs::Detail
{

	namespace
	{

		struct Work
		{
			std::vector<std::function<void()>> Stops; // Main thread.
			std::atomic<bool> Stopping{ false };
		};

		thread_local const HelperOwner* working = nullptr; // On a helper: whose task it runs.

		// Never destroyed: helpers may still look at theirs while the statics go.
		Work& WorkOf(const HelperOwner& owner)
		{
			static std::mutex& lock = *new std::mutex;
			static std::map<const HelperOwner*, Work>& all = *new std::map<const HelperOwner*, Work>;
			const std::lock_guard guard(lock);
			return all[&owner];
		}

	} // namespace

	void AtShutdown(const HelperOwner& owner, std::function<void()> stop) { WorkOf(owner).Stops.push_back(std::move(stop)); }

	void StopWork(const HelperOwner& owner)
	{
		Work& work = WorkOf(owner);
		work.Stopping = true;

		for (const auto& stop : std::exchange(work.Stops, {}))
		{
			stop();
		}
	}

	void ResumeWork(const HelperOwner& owner) { WorkOf(owner).Stopping = false; }

	void ForEachTask(const HelperOwner& owner, int count, const std::function<void(int)>& task, int workers)
	{
		if (count <= 0)
		{
			return;
		}

		if (workers <= 0)
		{
			const int cores = static_cast<int>(std::thread::hardware_concurrency());
			workers = working ? std::max(cores / 6, 1) : std::clamp(cores - 4, 1, 12);
		}

		workers = std::min(workers, count);
		// What is called from a helper belongs to whoever the helper works for.
		const HelperOwner& whose = working ? *working : owner;
		const std::atomic<bool>& stopping = WorkOf(whose).Stopping;
		std::atomic<int> next{ 0 };
		std::exception_ptr error;
		std::mutex errorLock;
		const auto run = [&]
		{
			for (int i = next.fetch_add(1); i < count; i = next.fetch_add(1))
			{
				try
				{
					if (stopping.load(std::memory_order_relaxed))
					{
						throw std::runtime_error("Stopped: the program is ending");
					}

					task(i);
				}
				catch (...)
				{
					const std::lock_guard lock(errorLock);
					error = error ? error : std::current_exception();
					next = count;
				}
			}
		};

		if (workers == 1)
		{
			run();
		}
		else
		{
			std::vector<std::thread> threads;
			threads.reserve(static_cast<std::size_t>(workers));

			for (int w = 0; w < workers; ++w)
			{
				threads.emplace_back(
					[&]
					{
						Swim::Platform::SetCurrentThreadName("Helper task");
						Swim::Platform::SetCurrentThreadBackground();
						working = &whose;
						run();
					});
			}

			for (auto& thread : threads)
			{
				thread.join();
			}
		}

		if (error)
		{
			std::rethrow_exception(error);
		}
	}

} // namespace Swim::Jobs::Detail
