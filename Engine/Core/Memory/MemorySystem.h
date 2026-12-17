#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/IAllocator.h"
#include "Engine/Core/Memory/MemoryTypes.h"
#include "Engine/Core/Memory/TrackedAllocator.h"

#include <cstddef>
#include <cstdint>
#include <mutex>

namespace Core
{
	class DF_API MemorySystem
	{
	public:
		static MemorySystem& get() noexcept;

		static IAllocator& getGeneralAllocator() noexcept;

		static TrackedAllocator& getTrackedAllocator() noexcept;

		static void pushTag(MemoryTag tag) noexcept;

		static void popTag() noexcept;

		static MemoryTag getActiveTag() noexcept;

		void* allocate(size_t size, size_t alignment = alignof(std::max_align_t), const char* file = nullptr,
			uint32_t line = 0);
		void deallocate(void* ptr) noexcept;

		void recordAllocation(MemoryTag tag, size_t bytes) noexcept;
		void recordDeallocation(MemoryTag tag, size_t bytes) noexcept;

		AllocationStats getTagStats(MemoryTag tag) const noexcept;
		AllocationStats getTotalStats() const noexcept;
		void setTagBudget(MemoryTag tag, size_t budgetBytes) noexcept;

		static size_t dumpLeaks();

	private:
		MemorySystem();
		~MemorySystem() = default;

		MemorySystem(const MemorySystem&) = delete;
		MemorySystem& operator=(const MemorySystem&) = delete;

		TrackedAllocator m_trackedAllocator;
		mutable std::mutex m_statsMutex;
		AllocationStats m_stats[static_cast<size_t>(MemoryTag::Count)] = {};
		mutable size_t m_totalPeakBytes = 0;
	};
}

// Tracked Allocation Macros
#ifndef DF_TRACKED_ALLOC
#define DF_TRACKED_ALLOC(size, tag)                                                                                    \
	::Core::MemorySystem::getTrackedAllocator().allocateTracked((size), alignof(std::max_align_t), (tag), __FILE__,    \
		__LINE__, true)
#endif

#ifndef DF_TRACKED_FREE
#define DF_TRACKED_FREE(ptr) ::Core::MemorySystem::getTrackedAllocator().deallocate((ptr))
#endif

#ifndef DF_TRACKED_NEW
#define DF_TRACKED_NEW(Type, ...)                                                                                      \
	(                                                                                                                  \
		[](auto&&... args) -> Type*                                                                                    \
		{                                                                                                              \
			void* mem = ::Core::MemorySystem::getTrackedAllocator().allocateTracked(sizeof(Type), alignof(Type),       \
				::Core::MemorySystem::getActiveTag(), __FILE__, __LINE__, true);                                       \
			if (!mem) return nullptr;                                                                                  \
			return ::new (mem) Type(std::forward<decltype(args)>(args)...);                                            \
		})(__VA_ARGS__)
#endif
