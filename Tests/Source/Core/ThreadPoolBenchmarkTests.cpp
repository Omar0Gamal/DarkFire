#include "Engine/Core/Jobs/ThreadPool.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <thread>
#include <vector>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

// Throughput benchmark for df::ThreadPool. Skipped in normal runs; run it with
//   Tests.exe -tc="ThreadPool benchmark" --no-skip
// Each scenario runs kRepeats times and prints the median in milliseconds.
namespace
{
	constexpr int kRepeats = 7;

	// A few hundred nanoseconds of arithmetic the optimiser cannot remove.
	float spin(size_t seed)
	{
		float v = static_cast<float>(seed % 97) * 0.01f;
		for (int i = 0; i < 64; ++i)
		{
			v = std::sqrt(v * v + 1.0f) * 0.999f;
		}
		volatile float keep = v; // the store cannot be removed, so neither can the loop
		return keep;
	}

	template<typename Fn>
	double medianMs(Fn&& fn)
	{
		std::vector<double> samples;
		for (int r = 0; r < kRepeats; ++r)
		{
			const auto start = std::chrono::steady_clock::now();
			fn();
			const auto end = std::chrono::steady_clock::now();
			samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
		}
		std::sort(samples.begin(), samples.end());
		return samples[samples.size() / 2];
	}

	// Each task enqueues two children until depth reaches zero: 2^(depth+1) - 1 tasks, all spawned by workers.
	void forkTree(df::ThreadPool& pool, int depth, std::atomic<int>& remaining)
	{
		spin(static_cast<size_t>(depth));
		if (depth > 0)
		{
			pool.enqueue([&pool, depth, &remaining]() { forkTree(pool, depth - 1, remaining); });
			pool.enqueue([&pool, depth, &remaining]() { forkTree(pool, depth - 1, remaining); });
		}
		remaining.fetch_sub(1, std::memory_order_acq_rel);
	}
}

TEST_CASE("ThreadPool benchmark" * doctest::skip())
{
	df::ThreadPool pool;
	std::printf("[bench] workers: %u\n", pool.getThreadCount());
	std::atomic<float> sink{0.0f};

	const double tasks = medianMs(
		[&]()
		{
			constexpr int kTasks = 100000;
			std::vector<std::future<float>> futures;
			futures.reserve(kTasks);
			for (int i = 0; i < kTasks; ++i)
			{
				futures.push_back(pool.enqueue([i]() { return spin(static_cast<size_t>(i)); }));
			}
			float total = 0.0f;
			for (auto& f : futures)
			{
				total += f.get();
			}
			sink.store(total);
		});
	std::printf("[bench] 100k small tasks from one thread: %.2f ms\n", tasks);

	const double flat = medianMs(
		[&]()
		{
			for (int round = 0; round < 20; ++round)
			{
				pool.parallelFor(100000, [&](size_t i) { spin(i); });
			}
		});
	std::printf("[bench] parallelFor 20 x 100k items: %.2f ms\n", flat);

	const double nested = medianMs([&]()
		{ pool.parallelFor(64, [&](size_t outer) { pool.parallelFor(4096, [&](size_t i) { spin(outer + i); }); }); });
	std::printf("[bench] nested parallelFor 64 x 4096 items: %.2f ms\n", nested);

	const double fork = medianMs(
		[&]()
		{
			constexpr int kDepth = 15;
			std::atomic<int> remaining{(1 << (kDepth + 1)) - 1};
			pool.enqueue([&pool, &remaining]() { forkTree(pool, kDepth, remaining); });
			while (remaining.load(std::memory_order_acquire) > 0)
			{
				std::this_thread::yield();
			}
		});
	std::printf("[bench] fork tree, 65535 tasks spawned by workers: %.2f ms\n", fork);

	CHECK(sink.load() >= 0.0f);
}
