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
		static MemorySystem& Get() noexcept;
		static MemorySystem& get() noexcept { return Get(); }

		static IAllocator& GetGeneralAllocator() noexcept;
		static IAllocator& getGeneralAllocator() noexcept { return GetGeneralAllocator(); }

		static TrackedAllocator& GetTrackedAllocator() noexcept;
		static TrackedAllocator& getTrackedAllocator() noexcept { return GetTrackedAllocator(); }

		static void PushTag(MemoryTag tag) noexcept;
		static void pushTag(MemoryTag tag) noexcept { PushTag(tag); }

		static void PopTag() noexcept;
		static void popTag() noexcept { PopTag(); }

		static MemoryTag GetActiveTag() noexcept;
		static MemoryTag getActiveTag() noexcept { return GetActiveTag(); }

		void* allocate(size_t size, size_t alignment = alignof(std::max_align_t), const char* file = nullptr,
			uint32_t line = 0);
		void deallocate(void* ptr) noexcept;

		void recordAllocation(MemoryTag tag, size_t bytes) noexcept;
		void recordDeallocation(MemoryTag tag, size_t bytes) noexcept;

		AllocationStats getTagStats(MemoryTag tag) const noexcept;
		AllocationStats getTotalStats() const noexcept;
		void setTagBudget(MemoryTag tag, size_t budgetBytes) noexcept;

		static size_t DumpLeaks();
		static size_t dumpLeaks() { return DumpLeaks(); }

		// PascalCase aliases
		void* Allocate(size_t size, size_t alignment = alignof(std::max_align_t), const char* file = nullptr,
			uint32_t line = 0)
		{
			return allocate(size, alignment, file, line);
		}
		void Deallocate(void* ptr) noexcept { deallocate(ptr); }
		void RecordAllocation(MemoryTag tag, size_t bytes) noexcept { recordAllocation(tag, bytes); }
		void RecordDeallocation(MemoryTag tag, size_t bytes) noexcept { recordDeallocation(tag, bytes); }
		AllocationStats GetTagStats(MemoryTag tag) const noexcept { return getTagStats(tag); }
		AllocationStats GetTotalStats() const noexcept { return getTotalStats(); }
		void SetTagBudget(MemoryTag tag, size_t budgetBytes) noexcept { setTagBudget(tag, budgetBytes); }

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
	::Core::MemorySystem::GetTrackedAllocator().allocateTracked((size), alignof(std::max_align_t), (tag), __FILE__,    \
		__LINE__, true)
#endif

#ifndef DF_TRACKED_FREE
#define DF_TRACKED_FREE(ptr) ::Core::MemorySystem::GetTrackedAllocator().deallocate((ptr))
#endif

#ifndef DF_TRACKED_NEW
#define DF_TRACKED_NEW(Type, ...)                                                                                      \
	(                                                                                                                  \
		[](auto&&... args) -> Type*                                                                                    \
		{                                                                                                              \
			void* mem = ::Core::MemorySystem::GetTrackedAllocator().allocateTracked(sizeof(Type), alignof(Type),       \
				::Core::MemorySystem::GetActiveTag(), __FILE__, __LINE__, true);                                       \
			if (!mem) return nullptr;                                                                                  \
			return ::new (mem) Type(std::forward<decltype(args)>(args)...);                                            \
		})(__VA_ARGS__)
#endif
