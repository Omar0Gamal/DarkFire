#include "Engine/Core/Jobs/ThreadPool.h"

#include <atomic>
#include <future>
#include <memory>
#include <thread>
#include <vector>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

namespace
{
	// Runs parallelFor over count indices and returns how often each index was visited.
	std::vector<int> visitCounts(df::ThreadPool& pool, size_t count)
	{
		auto counts = std::make_unique<std::atomic<int>[]>(count);
		for (size_t i = 0; i < count; ++i)
		{
			counts[i].store(0);
		}
		pool.parallelFor(count, [&counts](size_t i) { counts[i].fetch_add(1, std::memory_order_relaxed); });

		std::vector<int> result(count);
		for (size_t i = 0; i < count; ++i)
		{
			result[i] = counts[i].load();
		}
		return result;
	}

	bool allVisitedOnce(const std::vector<int>& counts)
	{
		for (int c : counts)
		{
			if (c != 1)
			{
				return false;
			}
		}
		return true;
	}
}

TEST_SUITE("Core: thread pool")
{
	TEST_CASE("parallelFor visits every index exactly once")
	{
		df::ThreadPool pool(4);
		// Counts below, at and above the worker count, and ones that do not divide into the chunk size.
		for (size_t count : {size_t{1}, size_t{3}, size_t{4}, size_t{5}, size_t{17}, size_t{1000}, size_t{100003}})
		{
			CAPTURE(count);
			CHECK(allVisitedOnce(visitCounts(pool, count)));
		}

		bool called = false;
		pool.parallelFor(0, [&called](size_t) { called = true; });
		CHECK_FALSE(called);
	}

	TEST_CASE("a single-worker pool runs tasks and parallelFor")
	{
		df::ThreadPool pool(1);
		CHECK(pool.getThreadCount() == 1);
		CHECK(pool.enqueue([](int a, int b) { return a * b; }, 6, 7).get() == 42);
		CHECK(allVisitedOnce(visitCounts(pool, 257)));
	}

	TEST_CASE("parallelFor called from a task or from a parallelFor body completes")
	{
		df::ThreadPool pool(4);

		// From inside a task, i.e. on a worker thread.
		auto nested = pool.enqueue([&pool]() { return visitCounts(pool, 500); });
		CHECK(allVisitedOnce(nested.get()));

		// From inside another parallelFor body, which runs on workers and on the calling thread.
		constexpr size_t kOuter = 16;
		constexpr size_t kInner = 64;
		std::atomic<size_t> innerVisits{0};
		pool.parallelFor(kOuter,
			[&pool, &innerVisits](size_t)
			{
				pool.parallelFor(kInner,
					[&innerVisits](size_t) { innerVisits.fetch_add(1, std::memory_order_relaxed); });
			});
		CHECK(innerVisits.load() == kOuter * kInner);
	}

	TEST_CASE("tasks enqueued from several threads all run")
	{
		df::ThreadPool pool(4);
		constexpr int kProducers = 4;
		constexpr int kTasksPerProducer = 1000;

		std::vector<std::vector<std::future<int>>> futures(kProducers);
		std::vector<std::thread> producers;
		for (int p = 0; p < kProducers; ++p)
		{
			producers.emplace_back(
				[&pool, &futures, p]()
				{
					futures[p].reserve(kTasksPerProducer);
					for (int i = 0; i < kTasksPerProducer; ++i)
					{
						futures[p].push_back(pool.enqueue([](int v) { return v; }, i));
					}
				});
		}
		for (auto& producer : producers)
		{
			producer.join();
		}

		long long sum = 0;
		for (auto& list : futures)
		{
			for (auto& f : list)
			{
				sum += f.get();
			}
		}
		constexpr long long kExpected =
			kProducers * (static_cast<long long>(kTasksPerProducer - 1) * kTasksPerProducer / 2);
		CHECK(sum == kExpected);
	}

	TEST_CASE("destroying the pool runs the tasks already queued")
	{
		std::atomic<int> completed{0};
		constexpr int kTasks = 200;
		{
			df::ThreadPool pool(2);
			for (int i = 0; i < kTasks; ++i)
			{
				pool.enqueue(
					[&completed]()
					{
						std::this_thread::yield();
						completed.fetch_add(1, std::memory_order_relaxed);
					});
			}
		}
		CHECK(completed.load() == kTasks);
	}
}
