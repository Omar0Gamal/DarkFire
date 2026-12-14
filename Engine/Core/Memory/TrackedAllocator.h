#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/IAllocator.h"
#include "Engine/Core/Memory/MemoryTypes.h"

#include <cstddef>
#include <cstdint>
#include <mutex>

namespace Core
{
    struct AllocationHeader
    {
        uint32_t frontCanary = 0xCAFEBABE;
        uint32_t magic = 0x44464D4D; // 'DFMM'
        size_t size = 0;
        void* baseAddress = nullptr;
        MemoryTag tag = MemoryTag::Default;
        const char* file = nullptr;
        uint32_t line = 0;
        void* callstack[6] = {};
        AllocationHeader* prev = nullptr;
        AllocationHeader* next = nullptr;
    };

    class DF_API TrackedAllocator : public IAllocator
    {
    public:
        static constexpr uint32_t FRONT_CANARY = 0xCAFEBABE;
        static constexpr uint32_t TAIL_CANARY = 0xDEADBEEF;
        static constexpr uint32_t FREED_CANARY = 0xFEEEFEEE;
        static constexpr uint8_t CLEAN_MEM_PATTERN = 0xCD;
        static constexpr uint8_t DEAD_MEM_PATTERN = 0xDD;

        TrackedAllocator();
        ~TrackedAllocator() override;

        TrackedAllocator(const TrackedAllocator&) = delete;
        TrackedAllocator& operator=(const TrackedAllocator&) = delete;

        void* allocate(size_t bytes, size_t alignment = alignof(std::max_align_t)) override;
        void* allocateTracked(size_t bytes, size_t alignment, MemoryTag tag, const char* file, uint32_t line, bool captureStack = true);
        void deallocate(void* ptr, size_t bytes = 0, size_t alignment = alignof(std::max_align_t)) override;

        bool validateAllocation(const void* ptr) const noexcept;
        bool repairCanaries(void* ptr) noexcept;
        void setSuppressCorruptionAssert(bool suppress) noexcept { m_suppressCorruptionAssert = suppress; }
        size_t getCorruptionCount() const noexcept { return m_corruptionCount; }
        size_t dumpActiveAllocations() const;
        size_t getActiveAllocationCount() const noexcept { return m_activeAllocations; }
        size_t getActiveBytes() const noexcept { return m_activeBytes; }
        const AllocationHeader* getHead() const noexcept { return m_head; }

        // PascalCase aliases
        bool ValidateAllocation(const void* ptr) const noexcept { return validateAllocation(ptr); }
        bool RepairCanaries(void* ptr) noexcept { return repairCanaries(ptr); }
        void SetSuppressCorruptionAssert(bool suppress) noexcept { setSuppressCorruptionAssert(suppress); }
        size_t GetCorruptionCount() const noexcept { return getCorruptionCount(); }
        size_t DumpActiveAllocations() const { return dumpActiveAllocations(); }
        size_t GetActiveAllocationCount() const noexcept { return getActiveAllocationCount(); }
        size_t GetActiveBytes() const noexcept { return getActiveBytes(); }
        const AllocationHeader* GetHead() const noexcept { return getHead(); }

    private:
        void* m_heap = nullptr;
        AllocationHeader* m_head = nullptr;
        size_t m_activeAllocations = 0;
        size_t m_activeBytes = 0;
        size_t m_corruptionCount = 0;
        bool m_suppressCorruptionAssert = false;
        mutable std::mutex m_mutex;
    };
}
