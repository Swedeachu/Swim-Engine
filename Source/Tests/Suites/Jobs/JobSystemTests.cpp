#include "Engine/Jobs/JobSystem.h"
#include "Engine/Memory/ScratchArena.h"
#include "Tests/Framework/Test.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace
{

	// Every case needs a live scheduler, and the job system is explicit about its
	// own lifecycle, so a small scoped helper keeps shutdown correct even when a
	// requirement aborts a case early.
	class ScopedJobSystem
	{

	public:

		explicit ScopedJobSystem(
			std::uint32_t workerThreads = 2,
			std::uint32_t blockingThreads = 1,
			std::uint32_t externalThreads = 0)
		{
			Swim::Jobs::JobSystemDesc desc{};
			desc.WorkerThreads = workerThreads;
			desc.BlockingThreads = blockingThreads;
			desc.ExternalThreads = externalThreads;
			initialized = jobs.Initialize(desc);
		}

		~ScopedJobSystem()
		{
			if (initialized && jobs.IsRunning())
			{
				jobs.Shutdown();
			}
		}

		ScopedJobSystem(const ScopedJobSystem&) = delete;

		ScopedJobSystem& operator=(const ScopedJobSystem&) = delete;

		bool IsInitialized() const
		{
			return initialized;
		}

		Swim::Jobs::JobSystem& Get()
		{
			return jobs;
		}

	private:

		Swim::Jobs::JobSystem jobs;
		bool initialized = false;

	};

}

SWIM_TEST("Jobs.JobSystem", "InitializeReservesEveryWorkerSlot")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());
	SWIM_CHECK_EQUAL(scoped.Get().GetWorkerSlotCount(), std::uint32_t{ 3 });
}

#if defined(_WIN32)
SWIM_TEST("Jobs.JobSystem", "WorkerCountOverrideAndLowerWorkerPriority")
{
	// The environment sets the default count only; an explicit count wins; junk is ignored.
	_putenv_s("SWIM_JOB_WORKERS", "3");
	{
		ScopedJobSystem scoped(0);
		SWIM_REQUIRE(scoped.IsInitialized());
		SWIM_CHECK_EQUAL(scoped.Get().GetWorkerThreadCount(), std::uint32_t{ 3 });
	}
	{
		ScopedJobSystem scoped(2);
		SWIM_REQUIRE(scoped.IsInitialized());
		SWIM_CHECK_EQUAL(scoped.Get().GetWorkerThreadCount(), std::uint32_t{ 2 });
	}
	_putenv_s("SWIM_JOB_WORKERS", "lots");
	{
		ScopedJobSystem scoped(0);
		SWIM_REQUIRE(scoped.IsInitialized());
		SWIM_CHECK(scoped.Get().GetWorkerThreadCount() >= 1);
	}
	_putenv_s("SWIM_JOB_WORKERS", "");

	// Lowered: compute workers run below normal; the calling thread keeps its priority.
	Swim::Jobs::JobSystem jobs;
	Swim::Jobs::JobSystemDesc desc{};
	desc.WorkerThreads = 2;
	desc.LowerWorkerPriority = true;
	SWIM_REQUIRE(jobs.Initialize(desc));
	std::atomic<int> lowered{ 0 };
	std::atomic<int> normal{ 0 };
	std::vector<Swim::Jobs::JobHandle> handles;
	const std::thread::id caller = std::this_thread::get_id();

	for (int i = 0; i < 64; ++i)
	{
		handles.push_back(jobs.CreateJob([&](std::uint32_t)
		{
			if (std::this_thread::get_id() == caller)
			{
				return; // The caller helping while it waits.
			}

			std::this_thread::sleep_for(std::chrono::microseconds(200));
			(GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_BELOW_NORMAL ? lowered : normal).fetch_add(1);
		}));
		jobs.Submit(handles.back());
	}

	std::this_thread::sleep_for(std::chrono::milliseconds(50)); // The workers take the jobs.

	for (auto& handle : handles)
	{
		jobs.Wait(handle);
	}

	SWIM_CHECK(lowered.load() > 0);
	SWIM_CHECK_EQUAL(normal.load(), 0);
	SWIM_CHECK_EQUAL(GetThreadPriority(GetCurrentThread()), THREAD_PRIORITY_NORMAL);
	jobs.Shutdown();
}
#endif

SWIM_TEST("Jobs.JobSystem", "DependenciesOrderExecution")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());
	Swim::Jobs::JobSystem& jobs = scoped.Get();

	std::atomic<int> dependencyValue{ 0 };
	auto first = jobs.CreateJob([&](std::uint32_t)
	{
		dependencyValue.store(7, std::memory_order_release);
	});
	auto second = jobs.CreateJob([&](std::uint32_t)
	{
		SWIM_CHECK_EQUAL(dependencyValue.load(std::memory_order_acquire), 7);
		dependencyValue.store(11, std::memory_order_release);
	});

	jobs.AddDependency(second, first);
	jobs.Submit(first);
	jobs.Wait(second);

	SWIM_CHECK_EQUAL(dependencyValue.load(std::memory_order_acquire), 11);
}

SWIM_TEST("Jobs.JobSystem", "ParallelForCoversEveryElement")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());

	std::vector<int> values(4096, 0);
	scoped.Get().ParallelFor(values.size(), 64, [&](std::size_t begin, std::size_t end, std::uint32_t)
	{
		for (std::size_t i = begin; i < end; ++i)
		{
			values[i] = static_cast<int>(i);
		}

	});

	bool everyElementWritten = true;

	for (std::size_t i = 0; i < values.size(); ++i)
	{
		if (values[i] != static_cast<int>(i))
		{
			everyElementWritten = false;
			break;
		}
	}

	SWIM_CHECK(everyElementWritten);
}

SWIM_TEST("Jobs.JobSystem", "ParallelForSplitsIntoAFewChunksEvenOnManyWorkers")
{
	// Many workers would otherwise split a set into workers * (workers - 1) partitions,
	// enough to overflow the submitting thread's task queue into inline execution.
	ScopedJobSystem scoped(16);
	SWIM_REQUIRE(scoped.IsInitialized());
	std::atomic<std::uint32_t> calls{ 0 };
	std::atomic<std::size_t> covered{ 0 };
	scoped.Get().ParallelFor(100000, 1, [&](std::size_t begin, std::size_t end, std::uint32_t)
	{
		calls.fetch_add(1);
		covered.fetch_add(end - begin);
	});
	SWIM_CHECK_EQUAL(covered.load(), std::size_t(100000));
	SWIM_CHECK(calls.load() <= Swim::Jobs::JobSystem::MaxParallelForTasks);
	SWIM_CHECK(calls.load() >= 2u);
}

SWIM_TEST("Jobs.JobSystem", "MainThreadJobsRunWithRewoundScratch")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());
	Swim::Jobs::JobSystem& jobs = scoped.Get();

	auto& mainScratch = Swim::Memory::GetThreadScratchArena();
	mainScratch.Reset();
	mainScratch.Allocate(32);
	const std::size_t mainScratchBaseline = mainScratch.GetStats().UsedBytes;

	bool mainThreadRan = false;
	bool mainThreadScratchAvailable = false;
	auto mainJob = jobs.ScheduleMainThread([&]()
	{
		mainThreadRan = true;
		auto& scratch = Swim::Memory::GetThreadScratchArena();
		scratch.Allocate(128);
		mainThreadScratchAvailable = scratch.GetStats().UsedBytes > mainScratchBaseline;
	});

	jobs.RunMainThreadJobs();
	jobs.Wait(mainJob);

	SWIM_CHECK(mainThreadRan);
	SWIM_CHECK(mainThreadScratchAvailable);
	SWIM_CHECK_EQUAL(mainScratch.GetStats().UsedBytes, mainScratchBaseline);
}

SWIM_TEST("Jobs.JobSystem", "TaskGroupsSubmitAndWaitTogether")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());
	Swim::Jobs::JobSystem& jobs = scoped.Get();

	std::atomic<int> groupValue{ 0 };
	Swim::Jobs::TaskGroup roots;
	roots.Add(jobs.CreateJob([&](std::uint32_t)
	{
		groupValue.fetch_add(1, std::memory_order_relaxed);
	}, Swim::Jobs::JobPriority::High));
	roots.Add(jobs.CreateJob([&](std::uint32_t)
	{
		groupValue.fetch_add(1, std::memory_order_relaxed);
	}, Swim::Jobs::JobPriority::Low));

	SWIM_CHECK_EQUAL(roots.Size(), std::size_t{ 2 });
	jobs.Submit(roots);
	jobs.Wait(roots);
	SWIM_CHECK_EQUAL(groupValue.load(std::memory_order_relaxed), 2);
}

SWIM_TEST("Jobs.JobSystem", "CancelledJobsSkipUserWork")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());
	Swim::Jobs::JobSystem& jobs = scoped.Get();

	bool cancelledRan = false;
	auto cancelled = jobs.CreateJob([&](std::uint32_t)
	{
		cancelledRan = true;
	});

	jobs.Cancel(cancelled);
	jobs.Submit(cancelled);
	jobs.Wait(cancelled);

	SWIM_CHECK(cancelled.IsCancellationRequested());
	SWIM_CHECK(!cancelledRan);
}

SWIM_TEST("Jobs.JobSystem", "BlockingLaneRunsScheduledWork")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());
	Swim::Jobs::JobSystem& jobs = scoped.Get();

	bool blockingRan = false;
	auto blocking = jobs.ScheduleBlocking([&]()
	{
		blockingRan = true;
	});
	jobs.Wait(blocking);
	SWIM_CHECK(blockingRan);
}

SWIM_TEST("Jobs.JobSystem", "HighPriorityBlockingWorkNeverWaitsBehindFiles")
{
	ScopedJobSystem scoped(2, 3);
	SWIM_REQUIRE(scoped.IsInitialized());
	Swim::Jobs::JobSystem& jobs = scoped.Get();

	// Four long reads hold both file lanes; what is urgent runs meanwhile.
	std::atomic<bool> release = false;
	std::atomic<int> reading = 0;
	std::atomic<int> most = 0;
	std::vector<Swim::Jobs::JobHandle> reads;

	for (int i = 0; i < 4; ++i)
	{
		reads.push_back(jobs.ScheduleBlocking([&]()
		{
			const int now = ++reading;
			int seen = most.load();

			while (seen < now && !most.compare_exchange_weak(seen, now))
			{
			}

			while (!release.load())
			{
				std::this_thread::yield();
			}

			--reading;
		}));
	}

	const auto urgent = jobs.ScheduleBlocking([]() {}, Swim::Jobs::JobPriority::High);
	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);

	while ((!urgent.IsComplete() || most.load() < 2) && std::chrono::steady_clock::now() < end)
	{
		std::this_thread::yield();
	}

	SWIM_CHECK(urgent.IsComplete());
	SWIM_CHECK(most.load() == 2);
	SWIM_CHECK(!reads.front().IsComplete());
	release = true;

	for (const auto& read : reads)
	{
		jobs.Wait(read);
	}
}

SWIM_TEST("Jobs.JobSystem", "ExternalThreadsRegisterIntoReservedSlots")
{
	// Registration claims one of the slots reserved through JobSystemDesc, and
	// it must be done from a thread the scheduler does not already own. The
	// owning thread is scheduler thread 0 and registering it as external would
	// discard that identity.
	ScopedJobSystem reserved(2, 1, 1);
	SWIM_REQUIRE(reserved.IsInitialized());
	Swim::Jobs::JobSystem& jobs = reserved.Get();

	bool registered = false;
	bool ranWorkWhileRegistered = false;

	std::thread external([&]()
	{
		registered = jobs.RegisterCurrentExternalThread();

		if (!registered)
		{
			return;
		}

		auto job = jobs.CreateJob([&](std::uint32_t)
		{
			ranWorkWhileRegistered = true;
		});
		jobs.Submit(job);
		jobs.Wait(job);

		jobs.UnregisterCurrentExternalThread();
	});
	external.join();

	SWIM_CHECK(registered);
	SWIM_CHECK(ranWorkWhileRegistered);
}

SWIM_TEST("Jobs.JobSystem", "ExternalThreadRegistrationFailsWithoutReservedSlots")
{
	ScopedJobSystem unreserved(2, 1, 0);
	SWIM_REQUIRE(unreserved.IsInitialized());
	Swim::Jobs::JobSystem& jobs = unreserved.Get();

	bool registered = true;
	std::thread external([&]()
	{
		registered = jobs.RegisterCurrentExternalThread();

		if (registered)
		{
			jobs.UnregisterCurrentExternalThread();
		}

	});
	external.join();

	SWIM_CHECK(!registered);
}

SWIM_TEST("Jobs.JobSystem", "ShutdownDrainsOutstandingWork")
{
	ScopedJobSystem scoped;
	SWIM_REQUIRE(scoped.IsInitialized());
	Swim::Jobs::JobSystem& jobs = scoped.Get();

	jobs.WaitForAll();
	jobs.Shutdown();
	SWIM_CHECK(!jobs.IsRunning());
}
