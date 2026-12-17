#pragma once

#include "Engine/Core/Defines.h"
#include <cstddef>
#include <cstdint>

namespace Core
{
	class DF_API PlatformMemory
	{
	public:
		static void* reserve(size_t bytes) noexcept;
		static bool commit(void* ptr, size_t bytes) noexcept;
		static void decommit(void* ptr, size_t bytes) noexcept;
		static void release(void* ptr) noexcept;
		static bool setGuardPage(void* addressAfterBuffer) noexcept;

		static size_t getPageSize() noexcept;
		static size_t getAllocationGranularity() noexcept;

		static constexpr size_t alignUp(size_t value, size_t alignment) noexcept
		{
			return (value + alignment - 1) & ~(alignment - 1);
		}

		static bool testGuardPageFault(void* guardPageAddress) noexcept;

		// camelCase aliases
	};
}
