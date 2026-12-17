#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/MemoryTypes.h"
#include <cstddef>
#include <cstdint>

namespace Core
{
	class DF_API MemoryTracker
	{
	public:
		[[nodiscard]] static size_t getActiveAllocationCount() noexcept;
		[[nodiscard]] static size_t getActiveBytes() noexcept;
		[[nodiscard]] static size_t getTotalAllocatedBytes() noexcept;
		[[nodiscard]] static size_t getTotalAllocationCount() noexcept;
		[[nodiscard]] static size_t getTotalFreedBytes() noexcept;
		static size_t dumpLeaks();
	};

	class DF_API ScopedZeroHeapScope
	{
	public:
		explicit ScopedZeroHeapScope(bool assertOnDestruct = true) noexcept;
		~ScopedZeroHeapScope() noexcept;

		ScopedZeroHeapScope(const ScopedZeroHeapScope&) = delete;
		ScopedZeroHeapScope& operator=(const ScopedZeroHeapScope&) = delete;
		ScopedZeroHeapScope(ScopedZeroHeapScope&&) = delete;
		ScopedZeroHeapScope& operator=(ScopedZeroHeapScope&&) = delete;

		[[nodiscard]] size_t getAllocationDelta() const noexcept;
		[[nodiscard]] size_t getByteDelta() const noexcept;
		[[nodiscard]] bool hasAllocations() const noexcept { return getAllocationDelta() > 0; }
		[[nodiscard]] bool hasViolations() const noexcept { return hasAllocations(); }
		void assertZeroAllocations() const;

	private:
		size_t m_startTotalAllocs = 0;
		size_t m_startActiveAllocs = 0;
		size_t m_startAllocatedBytes = 0;
		bool m_assertOnDestruct = true;
	};
}
