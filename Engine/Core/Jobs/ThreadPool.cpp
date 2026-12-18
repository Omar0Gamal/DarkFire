#include "Engine/Core/Jobs/ThreadPool.h"
#include <algorithm>

namespace df
{
	namespace
	{
		// Which pool, if any, the current thread works for. A thread belongs to at most one pool.
		struct WorkerIdentity
		{
			const ThreadPool* pool = nullptr;
			uint32_t index = UINT32_MAX;
		};
		thread_local WorkerIdentity t_worker;

		// Shared by one parallelFor call and the helper tasks it submits. Helpers that start after every index has
		// been claimed find nothing to do and only touch this heap block, never the caller's stack.
		struct ParallelForState
		{
			const std::function<void(size_t)>* func = nullptr;
			size_t count = 0;
			size_t chunkSize = 1;
			std::atomic<size_t> nextIndex{0};
			std::atomic<size_t> completed{0};
			std::mutex doneMutex;
			std::condition_variable doneCv;

			// Claims and runs chunks until none are left.
			void runChunks()
			{
				while (true)
				{
					const size_t start = nextIndex.fetch_add(chunkSize, std::memory_order_relaxed);
					if (start >= count)
					{
						return;
					}
					const size_t end = std::min(count, start + chunkSize);
					for (size_t i = start; i < end; ++i)
					{
						(*func)(i);
					}
					// func is only dereferenced for claimed indices, and the caller cannot return before every
					// claimed index is counted here, so it is still alive above.
					if (completed.fetch_add(end - start, std::memory_order_acq_rel) + (end - start) == count)
					{
						std::lock_guard<std::mutex> lock(doneMutex);
						doneCv.notify_all();
					}
				}
			}
		};
	}

	ThreadPool::ThreadPool(uint32_t threadCount)
	{
		if (threadCount == 0)
		{
			threadCount = std::max(1u, std::thread::hardware_concurrency());
		}

		m_localQueues.reserve(threadCount);
		for (uint32_t i = 0; i < threadCount; ++i)
		{
			m_localQueues.push_back(std::make_unique<WorkQueue>());
		}

		m_workers.reserve(threadCount);
		for (uint32_t i = 0; i < threadCount; ++i)
		{
			m_workers.emplace_back([this, i]() { workerLoop(i); });
		}
	}

	ThreadPool::~ThreadPool()
	{
		{
			std::lock_guard<std::mutex> lock(m_sleepMutex);
			m_stop.store(true);
		}
		m_wakeCv.notify_all();
		for (std::thread& worker : m_workers)
		{
			if (worker.joinable())
			{
				worker.join();
			}
		}
	}

	uint32_t ThreadPool::currentWorkerIndex() const noexcept
	{
		return t_worker.pool == this ? t_worker.index : UINT32_MAX;
	}

	void ThreadPool::wakeOne()
	{
		// Taking the lock orders this wake-up after a sleeping worker's predicate check, so it cannot be lost.
		{
			std::lock_guard<std::mutex> lock(m_sleepMutex);
		}
		m_wakeCv.notify_one();
	}

	bool ThreadPool::submit(Task task)
	{
		if (m_stop.load(std::memory_order_acquire))
		{
			return false;
		}

		// Counted before it is queued: a worker that takes it and decrements first cannot wrap the counter, and a
		// worker deciding whether to shut down never sees zero while a task is on its way in.
		m_pendingTasks.fetch_add(1, std::memory_order_acq_rel);
		const uint32_t self = currentWorkerIndex();
		WorkQueue& queue = (self != UINT32_MAX) ? *m_localQueues[self] : m_injectionQueue;
		{
			std::lock_guard<std::mutex> lock(queue.mutex);
			queue.tasks.push_back(std::move(task));
		}
		wakeOne();
		return true;
	}

	bool ThreadPool::takeTask(uint32_t workerIndex, Task& out)
	{
		// Own deque, newest first.
		if (workerIndex != UINT32_MAX)
		{
			WorkQueue& own = *m_localQueues[workerIndex];
			std::lock_guard<std::mutex> lock(own.mutex);
			if (!own.tasks.empty())
			{
				out = std::move(own.tasks.back());
				own.tasks.pop_back();
				return true;
			}
		}

		// Tasks submitted from outside the pool, oldest first.
		{
			std::lock_guard<std::mutex> lock(m_injectionQueue.mutex);
			if (!m_injectionQueue.tasks.empty())
			{
				out = std::move(m_injectionQueue.tasks.front());
				m_injectionQueue.tasks.pop_front();
				return true;
			}
		}

		// Steal the oldest task from another worker, starting with the next one so thieves spread out.
		const uint32_t workerCount = static_cast<uint32_t>(m_localQueues.size());
		const uint32_t first = (workerIndex == UINT32_MAX) ? 0 : workerIndex + 1;
		for (uint32_t n = 0; n < workerCount; ++n)
		{
			const uint32_t victim = (first + n) % workerCount;
			if (victim == workerIndex)
			{
				continue;
			}
			WorkQueue& other = *m_localQueues[victim];
			std::lock_guard<std::mutex> lock(other.mutex);
			if (!other.tasks.empty())
			{
				out = std::move(other.tasks.front());
				other.tasks.pop_front();
				return true;
			}
		}
		return false;
	}

	void ThreadPool::workerLoop(uint32_t workerIndex)
	{
		t_worker = {this, workerIndex};
		while (true)
		{
			Task task;
			if (takeTask(workerIndex, task))
			{
				m_pendingTasks.fetch_sub(1, std::memory_order_acq_rel);
				task();
				continue;
			}

			std::unique_lock<std::mutex> lock(m_sleepMutex);
			m_wakeCv.wait(lock,
				[this]() { return m_stop.load() || m_pendingTasks.load(std::memory_order_acquire) > 0; });
			// Shutting down only once every queued task has run.
			if (m_stop.load() && m_pendingTasks.load(std::memory_order_acquire) == 0)
			{
				return;
			}
		}
	}

	void ThreadPool::parallelFor(size_t count, const std::function<void(size_t)>& func)
	{
		if (count == 0)
		{
			return;
		}

		const size_t workerCount = m_workers.size();
		if (workerCount == 0 || count == 1 || m_stop.load(std::memory_order_acquire))
		{
			for (size_t i = 0; i < count; ++i)
			{
				func(i);
			}
			return;
		}

		auto state = std::make_shared<ParallelForState>();
		state->func = &func;
		state->count = count;
		state->chunkSize = std::max<size_t>(1, count / (workerCount * 4));

		// One helper per worker, but no more helpers than chunks the caller will not run itself.
		const size_t chunkCount = (count + state->chunkSize - 1) / state->chunkSize;
		const size_t helperCount = std::min(workerCount, chunkCount - 1);
		for (size_t h = 0; h < helperCount; ++h)
		{
			if (!submit([state]() { state->runChunks(); }))
			{
				break;
			}
		}

		state->runChunks();

		// Every index has been claimed. Only threads already running a chunk can still hold one, and they finish
		// it without waiting on anything this thread owns, so blocking here cannot deadlock, even when this thread
		// is a worker or the call is nested.
		std::unique_lock<std::mutex> lock(state->doneMutex);
		state->doneCv.wait(lock,
			[&state]() { return state->completed.load(std::memory_order_acquire) == state->count; });
	}
}
