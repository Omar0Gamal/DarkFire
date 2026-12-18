#pragma once

#include "Engine/Core/Defines.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

namespace df
{
	// Work-stealing thread pool.
	//
	// Every worker owns a deque. A task submitted from a worker goes to the back of that worker's deque, and the
	// worker pops from the back (newest first, so the data a task just touched is still in cache). A task submitted
	// from any other thread goes to a shared injection queue. An idle worker takes from its own deque, then the
	// injection queue, then steals from the front (oldest first) of the other workers' deques. Each deque has its own
	// lock, so workers only contend when one steals from another.
	class DF_API ThreadPool
	{
	public:
		explicit ThreadPool(uint32_t threadCount = 0);
		~ThreadPool();

		ThreadPool(const ThreadPool&) = delete;
		ThreadPool& operator=(const ThreadPool&) = delete;

		// Runs f(args...) on a worker. Returns an empty (invalid) future once the pool is shutting down.
		template<typename F, typename... Args>
		auto enqueue(F&& f, Args&&... args) -> std::future<std::invoke_result_t<F, Args...>>
		{
			using ReturnType = std::invoke_result_t<F, Args...>;
			auto task = std::make_shared<std::packaged_task<ReturnType()>>(
				std::bind(std::forward<F>(f), std::forward<Args>(args)...));
			std::future<ReturnType> result = task->get_future();
			if (!submit([task]() { (*task)(); }))
			{
				return std::future<ReturnType>{};
			}
			return result;
		}

		// Calls func(i) for every i in [0, count) and returns when all calls have finished. The calling thread runs
		// chunks too. Safe to call from inside a task or another parallelFor body.
		void parallelFor(size_t count, const std::function<void(size_t)>& func);

		uint32_t getThreadCount() const { return static_cast<uint32_t>(m_workers.size()); }

	private:
		using Task = std::function<void()>;

		struct WorkQueue
		{
			std::mutex mutex;
			std::deque<Task> tasks;
		};

		bool submit(Task task);
		bool takeTask(uint32_t workerIndex, Task& out);
		void workerLoop(uint32_t workerIndex);
		void wakeOne();

		// Index of the calling thread among this pool's workers, or UINT32_MAX for any other thread.
		uint32_t currentWorkerIndex() const noexcept;

		std::vector<std::unique_ptr<WorkQueue>> m_localQueues;
		WorkQueue m_injectionQueue;
		std::vector<std::thread> m_workers;

		std::mutex m_sleepMutex;
		std::condition_variable m_wakeCv;
		std::atomic<size_t> m_pendingTasks{0};
		std::atomic<bool> m_stop{false};
	};
}
