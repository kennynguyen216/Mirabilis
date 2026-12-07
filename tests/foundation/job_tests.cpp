#include <doctest/doctest.h>
#include "Core/Jobs/JobSystem.h"
#include "HAL/PlatformMisc.h"
#include "Core/Log.h"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

using namespace FP;

namespace
{
	// Starts the job system for one test and always shuts it down.
	struct ScopedJobs
	{
		explicit ScopedJobs(JobSystemDesc desc = {}) { JobSystem::Initialize(desc); }
		~ScopedJobs() { JobSystem::Shutdown(); }
	};
}

TEST_CASE("Job_RunsManyAndCounts")
{
	ScopedJobs jobs;
	std::atomic<int32> sum{ 0 };
	JobCounter counter;
	for (int32 i = 1; i <= 10000; ++i)
		JobSystem::Run([&sum, i]() { sum.fetch_add(i, std::memory_order_relaxed); }, &counter);
	JobSystem::Wait(counter);
	CHECK(counter.IsDone());
	CHECK(sum.load() == 10000 * 10001 / 2);
}

TEST_CASE("Job_NestedWaitsParkFibers")
{
	// Few fibers on purpose. Parents wait on children, which only works if waiting frees the thread.
	JobSystemDesc desc;
	desc.FiberCount = 8;
	ScopedJobs jobs(desc);

	std::atomic<int32> leaves{ 0 };
	JobCounter parents;
	for (int32 p = 0; p < 4; ++p)
	{
		JobSystem::Run([&leaves]() {
			JobCounter children;
			for (int32 c = 0; c < 50; ++c)
				JobSystem::Run([&leaves]() { leaves.fetch_add(1, std::memory_order_relaxed); }, &children);
			JobSystem::Wait(children);
			CHECK(children.IsDone());
		}, &parents);
	}
	JobSystem::Wait(parents);
	CHECK(leaves.load() == 200);
}

TEST_CASE("Job_WaitParksInsteadOfBlocking")
{
	// One worker and a waiter that never helps. If a waiting job blocked its thread,
	// the child could never run and this would hang.
	JobSystemDesc desc;
	desc.WorkerCount = 1;
	ScopedJobs jobs(desc);

	std::atomic<int32> order{ 0 };
	int32 childSaw = -1;
	int32 parentSaw = -1;
	JobCounter parent;
	JobSystem::Run([&]() {
		JobCounter child;
		JobSystem::Run([&]() { childSaw = order.fetch_add(1); }, &child);
		CHECK(JobSystem::IsInsideJob());
		JobSystem::Wait(child);
		parentSaw = order.fetch_add(1);
	}, &parent);

	std::thread outsider([&parent]() { JobSystem::Wait(parent); });
	outsider.join();
	CHECK((childSaw == 0 && parentSaw == 1));
}

TEST_CASE("Job_WaitForPartialCounts")
{
	// Two workers on purpose: one spins on the blocked job, the other has to run the rest.
	JobSystemDesc desc;
	desc.WorkerCount = 2;
	ScopedJobs jobs(desc);
	JobCounter counter;
	std::atomic<bool> release{ false };
	JobSystem::Run([&release]() {
		while (!release.load())
			std::this_thread::yield();
	}, &counter);
	for (int32 i = 0; i < 9; ++i)
		JobSystem::Run([]() {}, &counter);

	// Wait from a thread that does not help, so the blocked job can never land on the waiter.
	std::thread waiter([&counter]() { JobSystem::Wait(counter, 1); });
	waiter.join();
	CHECK(counter.Get() == 1);
	release = true;
	JobSystem::Wait(counter);
	CHECK(counter.IsDone());
}

TEST_CASE("Job_RunsInlineWithoutTheSystem")
{
	CHECK(!JobSystem::IsInitialized());
	JobCounter counter;
	int32 ran = 0;
	JobSystem::Run([&ran]() { ++ran; }, &counter);
	CHECK((ran == 1 && counter.IsDone()));
}

TEST_CASE("Job_ThroughputComparedToThreads")
{
	ScopedJobs jobs;
	constexpr int32 Count = 20000;
	std::atomic<int32> done{ 0 };

	const double start = PlatformMisc::GetTimeSeconds();
	JobCounter counter;
	for (int32 i = 0; i < Count; ++i)
		JobSystem::Run([&done]() { done.fetch_add(1, std::memory_order_relaxed); }, &counter);
	JobSystem::Wait(counter);
	const double jobSeconds = PlatformMisc::GetTimeSeconds() - start;
	CHECK(done.load() == Count);

	FP_LOG("  %d jobs in %.2f ms (%.2f us each) on %d workers", Count, jobSeconds * 1000, jobSeconds / Count * 1e6, JobSystem::GetWorkerCount());
}

TEST_CASE("Job_ParallelForCoversEveryIndexOnce")
{
	ScopedJobs jobs;
	constexpr int32 Count = 10007; // not a multiple of the batch size
	// Atomics cannot move, so they live in a plain array rather than an Array.
	std::unique_ptr<std::atomic<int32>[]> hits(new std::atomic<int32>[Count]());
	JobSystem::ParallelFor(Count, 64, [&hits](int32 i) { hits[i].fetch_add(1, std::memory_order_relaxed); });
	bool allOnce = true;
	for (int32 i = 0; i < Count; ++i)
		allOnce &= hits[i].load() == 1;
	CHECK(allOnce);
}

TEST_CASE("Job_NestedParallelFor")
{
	ScopedJobs jobs;
	std::atomic<int64> sum{ 0 };
	JobSystem::ParallelFor(16, 1, [&sum](int32 outer) {
		JobSystem::ParallelFor(100, 10, [&sum, outer](int32 inner) { sum.fetch_add(outer * 100 + inner, std::memory_order_relaxed); });
	});
	CHECK(sum.load() == static_cast<int64>(1600) * 1599 / 2);
}

TEST_CASE("Job_NestedParallelForPastFiberCount")
{
	// More outer jobs than fibers, each parked on an inner ParallelFor. With a fixed pool every
	// fiber ends up parked and the inner jobs never start. The pool has to grow instead.
	// A hang cannot fail a doctest case from inside, so the watchdog ends the process.
	std::mutex mutex;
	std::condition_variable cv;
	bool finished = false;
	std::thread watchdog([&]() {
		std::unique_lock lock(mutex);
		if (!cv.wait_for(lock, std::chrono::seconds(20), [&]() { return finished; }))
		{
			std::fprintf(stderr, "Job_NestedParallelForPastFiberCount hung: job system deadlock\n");
			std::_Exit(1);
		}
	});

	{
		JobSystemDesc desc;
		desc.FiberCount = 16;
		ScopedJobs jobs(desc);
		std::atomic<int32> inner{ 0 };
		JobSystem::ParallelFor(200, 1, [&inner](int32) {
			JobSystem::ParallelFor(8, 1, [&inner](int32) { inner.fetch_add(1, std::memory_order_relaxed); });
		});
		CHECK(inner.load() == 200 * 8);
	}

	{
		std::lock_guard lock(mutex);
		finished = true;
	}
	cv.notify_all();
	watchdog.join();
}
