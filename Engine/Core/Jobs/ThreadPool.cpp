#include "Engine/Core/Jobs/ThreadPool.h"
#include <algorithm>

namespace Core
{
	ThreadPool::ThreadPool(uint32_t threadCount)
	{
		if (threadCount == 0)
		{
			threadCount = std::max(1u, std::thread::hardware_concurrency());
		}

		m_workers.reserve(threadCount);
		for (uint32_t i = 0; i < threadCount; ++i)
		{
			m_workers.emplace_back(
				[this]()
				{
					while (true)
					{
						std::function<void()> task;
						{
							std::unique_lock<std::mutex> lock(m_queueMutex);
							m_cv.wait(lock, [this]() { return m_stop || !m_tasks.empty(); });
							if (m_stop && m_tasks.empty())
							{
								return;
							}
							task = std::move(m_tasks.front());
							m_tasks.pop();
						}
						task();
					}
				});
		}
	}

	ThreadPool::~ThreadPool()
	{
		{
			std::unique_lock<std::mutex> lock(m_queueMutex);
			m_stop = true;
		}
		m_cv.notify_all();
		for (std::thread& worker : m_workers)
		{
			if (worker.joinable())
			{
				worker.join();
			}
		}
	}

	void ThreadPool::parallelFor(size_t count, const std::function<void(size_t)>& func)
	{
		if (count == 0)
		{
			return;
		}

		if (m_workers.empty() || m_stop.load(std::memory_order_relaxed))
		{
			for (size_t i = 0; i < count; ++i)
			{
				func(i);
			}
			return;
		}

		for (const auto& worker : m_workers)
		{
			if (worker.get_id() == std::this_thread::get_id())
			{
				for (size_t i = 0; i < count; ++i)
				{
					func(i);
				}
				return;
			}
		}

		const size_t numWorkers = m_workers.size();
		const size_t chunkSize = std::max<size_t>(1, count / (numWorkers * 4));
		const size_t numTasks = std::min<size_t>(numWorkers, count);

		std::atomic<size_t> nextIndex{0};
		std::atomic<size_t> activeWorkers{numTasks};
		std::mutex completionMutex;
		std::condition_variable completionCv;

		auto executeChunks = [&]()
		{
			while (true)
			{
				size_t start = nextIndex.fetch_add(chunkSize, std::memory_order_relaxed);
				if (start >= count)
				{
					break;
				}
				size_t end = (count - start < chunkSize) ? count : (start + chunkSize);
				for (size_t i = start; i < end; ++i)
				{
					func(i);
				}
			}
		};

		{
			std::unique_lock<std::mutex> lock(m_queueMutex);
			if (m_stop)
			{
				for (size_t i = 0; i < count; ++i)
				{
					func(i);
				}
				return;
			}

			for (size_t t = 0; t < numTasks; ++t)
			{
				m_tasks.emplace(
					[&executeChunks, &completionMutex, &activeWorkers, &completionCv]()
					{
						executeChunks();
						{
							std::lock_guard<std::mutex> lock(completionMutex);
							if (--activeWorkers == 0)
							{
								completionCv.notify_one();
							}
						}
					});
			}
		}
		m_cv.notify_all();

		// Calling thread also participates in executing chunks
		executeChunks();

		// Wait for all worker tasks to complete
		{
			std::unique_lock<std::mutex> lock(completionMutex);
			completionCv.wait(lock, [&activeWorkers]() { return activeWorkers.load(std::memory_order_relaxed) == 0; });
		}
	}
}
