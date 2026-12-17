#include "Engine/Core/Memory/MemoryTracker.h"
#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Log/Log.h"

namespace Core
{
	size_t MemoryTracker::getActiveAllocationCount() noexcept
	{
		return MemorySystem::GetTrackedAllocator().getActiveAllocationCount();
	}

	size_t MemoryTracker::getActiveBytes() noexcept
	{
		return MemorySystem::GetTrackedAllocator().getActiveBytes();
	}

	size_t MemoryTracker::getTotalAllocatedBytes() noexcept
	{
		return MemorySystem::Get().getTotalStats().totalAllocatedBytes;
	}

	size_t MemoryTracker::getTotalAllocationCount() noexcept
	{
		return MemorySystem::Get().getTotalStats().totalAllocationCount;
	}

	size_t MemoryTracker::getTotalFreedBytes() noexcept
	{
		return MemorySystem::Get().getTotalStats().totalFreedBytes;
	}

	size_t MemoryTracker::dumpLeaks()
	{
		return MemorySystem::DumpLeaks();
	}

	ScopedZeroHeapScope::ScopedZeroHeapScope(bool assertOnDestruct) noexcept
		: m_startTotalAllocs(MemorySystem::Get().getTotalStats().totalAllocationCount)
		, m_startActiveAllocs(MemorySystem::GetTrackedAllocator().getActiveAllocationCount())
		, m_startAllocatedBytes(MemorySystem::Get().getTotalStats().totalAllocatedBytes)
		, m_assertOnDestruct(assertOnDestruct)
	{
	}

	ScopedZeroHeapScope::~ScopedZeroHeapScope() noexcept
	{
		if (m_assertOnDestruct && hasAllocations())
		{
			Log::Get().error("Memory", "ScopedZeroHeapScope violated! {} heap allocations occurred in zero-heap scope!",
				getAllocationDelta());
			DF_ASSERT(!hasAllocations(),
				"ScopedZeroHeapScope violated: unexpected heap allocations during zero-allocation hot path!");
		}
	}

	size_t ScopedZeroHeapScope::getAllocationDelta() const noexcept
	{
		size_t currentTotal = MemorySystem::Get().getTotalStats().totalAllocationCount;
		return (currentTotal >= m_startTotalAllocs) ? (currentTotal - m_startTotalAllocs) : 0;
	}

	size_t ScopedZeroHeapScope::getByteDelta() const noexcept
	{
		size_t currentBytes = MemorySystem::Get().getTotalStats().totalAllocatedBytes;
		return (currentBytes >= m_startAllocatedBytes) ? (currentBytes - m_startAllocatedBytes) : 0;
	}

	void ScopedZeroHeapScope::assertZeroAllocations() const
	{
		DF_ASSERT(!hasAllocations(),
			"ScopedZeroHeapScope violated: unexpected heap allocations during zero-allocation hot path!");
	}
}
