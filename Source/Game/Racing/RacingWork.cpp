#include "Game/Racing/RacingWork.h"

#include "Game/Racing/RaceCommands.h"

#include "Engine/Platform/Thread.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace Game::Racing
{

	namespace
	{
		thread_local bool insideTask = false;
		std::atomic<bool> stopping{ false };

		std::vector<std::function<void()>>& Stops()
		{
			static std::vector<std::function<void()>> stops;
			return stops;
		}
	} // namespace

	void AtShutdown(std::function<void()> stop) { Stops().push_back(std::move(stop)); }

	void StopWork()
	{
		stopping = true;

		for (const auto& stop : std::exchange(Stops(), {}))
		{
			stop();
		}
	}

	void ForEachTask(int count, const std::function<void(int)>& task, int workers)
	{
		if (count <= 0)
		{
			return;
		}

		if (workers <= 0)
		{
			const int cores = static_cast<int>(std::thread::hardware_concurrency());
			workers = insideTask ? std::max(cores / 6, 1) : std::clamp(cores - 4, 1, 12);
		}

		workers = std::min(workers, count);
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
						Swim::Platform::SetCurrentThreadName("Racing content");
						Swim::Platform::SetCurrentThreadBackground();
						insideTask = true;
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

	LoadTimer::LoadTimer(const char* value)
	{
		if (RaceLogLevel() >= 2)
		{
			name = value;
			start = last = std::chrono::steady_clock::now();
		}
	}

	void LoadTimer::Mark(const char* part)
	{
		if (name)
		{
			const auto now = std::chrono::steady_clock::now();
			std::cout << "[Racing] load " << name << ": " << part << ' ' << std::chrono::duration<double, std::milli>(now - last).count() << " ms\n";
			last = now;
		}
	}

	LoadTimer::~LoadTimer()
	{
		last = start;
		Mark("total");
	}

} // namespace Game::Racing
