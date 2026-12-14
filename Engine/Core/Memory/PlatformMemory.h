#pragma once

#include "Engine/Core/Defines.h"
#include <cstddef>
#include <cstdint>

namespace Core
{
    class DF_API PlatformMemory
    {
    public:
        static void* Reserve(size_t bytes) noexcept;
        static bool Commit(void* ptr, size_t bytes) noexcept;
        static void Decommit(void* ptr, size_t bytes) noexcept;
        static void Release(void* ptr) noexcept;
        static bool SetGuardPage(void* addressAfterBuffer) noexcept;

        static size_t GetPageSize() noexcept;
        static size_t GetAllocationGranularity() noexcept;

        static constexpr size_t AlignUp(size_t value, size_t alignment) noexcept
        {
            return (value + alignment - 1) & ~(alignment - 1);
        }

        static bool TestGuardPageFault(void* guardPageAddress) noexcept;

        // camelCase aliases
        static void* reserve(size_t bytes) noexcept { return Reserve(bytes); }
        static bool commit(void* ptr, size_t bytes) noexcept { return Commit(ptr, bytes); }
        static void decommit(void* ptr, size_t bytes) noexcept { Decommit(ptr, bytes); }
        static void release(void* ptr) noexcept { Release(ptr); }
        static bool setGuardPage(void* addressAfterBuffer) noexcept { return SetGuardPage(addressAfterBuffer); }
        static size_t getPageSize() noexcept { return GetPageSize(); }
        static size_t getAllocationGranularity() noexcept { return GetAllocationGranularity(); }
        static constexpr size_t alignUp(size_t value, size_t alignment) noexcept { return AlignUp(value, alignment); }
        static bool testGuardPageFault(void* guardPageAddress) noexcept { return TestGuardPageFault(guardPageAddress); }
    };
}
