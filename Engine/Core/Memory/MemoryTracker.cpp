#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Log/Log.h"

namespace Core
{
	size_t MemoryTracker::getActiveAllocationCount() noexcept
	{
		return MemorySystem::getTrackedAllocator().getActiveAllocationCount();
	}

	size_t MemoryTracker::getActiveBytes() noexcept
	{
		return MemorySystem::getTrackedAllocator().getActiveBytes();
	}

	size_t MemoryTracker::getTotalAllocatedBytes() noexcept
	{
		return MemorySystem::get().getTotalStats().totalAllocatedBytes;
	}

	size_t MemoryTracker::getTotalAllocationCount() noexcept
	{
		return MemorySystem::get().getTotalStats().totalAllocationCount;
	}

	size_t MemoryTracker::getTotalFreedBytes() noexcept
	{
		return MemorySystem::get().getTotalStats().totalFreedBytes;
	}

	size_t MemoryTracker::dumpLeaks()
	{
		return MemorySystem::dumpLeaks();
	}

	ScopedZeroHeapScope::ScopedZeroHeapScope(bool assertOnDestruct) noexcept
		: m_startTotalAllocs(MemorySystem::get().getTotalStats().totalAllocationCount)
		, m_startActiveAllocs(MemorySystem::getTrackedAllocator().getActiveAllocationCount())
		, m_startAllocatedBytes(MemorySystem::get().getTotalStats().totalAllocatedBytes)
		, m_assertOnDestruct(assertOnDestruct)
	{
	}

	ScopedZeroHeapScope::~ScopedZeroHeapScope() noexcept
	{
		if (m_assertOnDestruct && hasAllocations())
		{
			Log::get().error("Memory", "ScopedZeroHeapScope violated! {} heap allocations occurred in zero-heap scope!",
				getAllocationDelta());
			DF_ASSERT(!hasAllocations(),
				"ScopedZeroHeapScope violated: unexpected heap allocations during zero-allocation hot path!");
		}
	}

	size_t ScopedZeroHeapScope::getAllocationDelta() const noexcept
	{
		size_t currentTotal = MemorySystem::get().getTotalStats().totalAllocationCount;
		return (currentTotal >= m_startTotalAllocs) ? (currentTotal - m_startTotalAllocs) : 0;
	}

	size_t ScopedZeroHeapScope::getByteDelta() const noexcept
	{
		size_t currentBytes = MemorySystem::get().getTotalStats().totalAllocatedBytes;
		return (currentBytes >= m_startAllocatedBytes) ? (currentBytes - m_startAllocatedBytes) : 0;
	}

	void ScopedZeroHeapScope::assertZeroAllocations() const
	{
		DF_ASSERT(!hasAllocations(),
			"ScopedZeroHeapScope violated: unexpected heap allocations during zero-allocation hot path!");
	}
}
