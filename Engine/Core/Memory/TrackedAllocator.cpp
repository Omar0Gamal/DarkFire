#include "Engine/Core/Memory/TrackedAllocator.h"
#include "Engine/Core/Log/Log.h"

#include <algorithm>
#include <cstring>

#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
    #define NOMINMAX
#endif
#include <windows.h>

namespace Core
{
    TrackedAllocator::TrackedAllocator()
    {
        m_heap = HeapCreate(0, 0, 0);
        DF_ASSERT(m_heap != nullptr, "Failed to create Win32 heap for TrackedAllocator!");
    }

    TrackedAllocator::~TrackedAllocator()
    {
        if (m_head)
        {
            dumpActiveAllocations();
        }

        if (m_heap)
        {
            HeapDestroy(static_cast<HANDLE>(m_heap));
            m_heap = nullptr;
        }
        m_head = nullptr;
        m_activeAllocations = 0;
        m_activeBytes = 0;
    }

    void* TrackedAllocator::allocateTracked(size_t bytes, size_t alignment, MemoryTag tag, const char* file, uint32_t line, bool captureStack)
    {
        if (bytes == 0)
        {
            return nullptr;
        }

        if (alignment < alignof(std::max_align_t))
        {
            alignment = alignof(std::max_align_t);
        }

        size_t rawSize = sizeof(AllocationHeader) + alignment + bytes + sizeof(uint32_t);
        void* rawBlock = HeapAlloc(static_cast<HANDLE>(m_heap), 0, rawSize);
        if (!rawBlock)
        {
            return nullptr;
        }

        uintptr_t rawAddress = reinterpret_cast<uintptr_t>(rawBlock);
        uintptr_t minUserAddress = rawAddress + sizeof(AllocationHeader);
        uintptr_t alignedUserAddress = (minUserAddress + (alignment - 1)) & ~(alignment - 1);
        uint8_t* userPtr = reinterpret_cast<uint8_t*>(alignedUserAddress);

        AllocationHeader* header = reinterpret_cast<AllocationHeader*>(userPtr - sizeof(AllocationHeader));
        header->frontCanary = FRONT_CANARY;
        header->magic = 0x44464D4D;
        header->size = bytes;
        header->baseAddress = rawBlock;
        header->tag = tag;
        header->file = file;
        header->line = line;
        header->prev = nullptr;
        header->next = nullptr;
        for (int i = 0; i < 6; ++i)
        {
            header->callstack[i] = nullptr;
        }

        if (captureStack)
        {
            CaptureStackBackTrace(2, 6, header->callstack, nullptr);
        }

        // Poison payload with clean pattern
        std::memset(userPtr, CLEAN_MEM_PATTERN, bytes);

        // Write tail canary
        uint32_t tailCanary = TAIL_CANARY;
        std::memcpy(userPtr + bytes, &tailCanary, sizeof(uint32_t));

        // Intrusive list insertion
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            header->next = m_head;
            if (m_head)
            {
                m_head->prev = header;
            }
            m_head = header;
            ++m_activeAllocations;
            m_activeBytes += bytes;
        }

        // DF_PROFILE_ALLOC_NAMED(userPtr, bytes, GetMemoryTagName(tag));

        return userPtr;
    }

    void* TrackedAllocator::allocate(size_t bytes, size_t alignment)
    {
        return allocateTracked(bytes, alignment, MemoryTag::Default, nullptr, 0, false);
    }

    bool TrackedAllocator::validateAllocation(const void* ptr) const noexcept
    {
        if (!ptr)
        {
            return true;
        }

        const uint8_t* bytePtr = static_cast<const uint8_t*>(ptr);
        const AllocationHeader* header = reinterpret_cast<const AllocationHeader*>(bytePtr - sizeof(AllocationHeader));

        if (header->frontCanary != FRONT_CANARY)
        {
            return false;
        }

        if (header->magic != 0x44464D4D)
        {
            return false;
        }

        uint32_t tailCanary = 0;
        std::memcpy(&tailCanary, bytePtr + header->size, sizeof(uint32_t));
        if (tailCanary != TAIL_CANARY)
        {
            return false;
        }

        return true;
    }

    bool TrackedAllocator::repairCanaries(void* ptr) noexcept
    {
        if (!ptr)
        {
            return false;
        }

        uint8_t* bytePtr = static_cast<uint8_t*>(ptr);
        AllocationHeader* header = reinterpret_cast<AllocationHeader*>(bytePtr - sizeof(AllocationHeader));

        header->frontCanary = FRONT_CANARY;
        header->magic = 0x44464D4D;
        uint32_t tailCanary = TAIL_CANARY;
        std::memcpy(bytePtr + header->size, &tailCanary, sizeof(uint32_t));
        return true;
    }

    void TrackedAllocator::deallocate(void* ptr, size_t bytes, size_t alignment)
    {
        (void)bytes;
        (void)alignment;

        if (!ptr)
        {
            return;
        }

        uint8_t* bytePtr = static_cast<uint8_t*>(ptr);
        AllocationHeader* header = reinterpret_cast<AllocationHeader*>(bytePtr - sizeof(AllocationHeader));

        std::unique_lock<std::mutex> lock(m_mutex);

        bool valid = validateAllocation(ptr);
        if (!valid)
        {
            ++m_corruptionCount;
            Log::Get().error("Memory", "Memory corruption detected in allocation at {} (size: {} bytes, tag: {})!",
                ptr, header->size, GetMemoryTagName(header->tag));
            if (!m_suppressCorruptionAssert)
            {
                DF_ASSERT(false, "Memory corruption detected in TrackedAllocator::deallocate!");
            }
        }

        // Unlink from intrusive doubly-linked list
        if (header->prev)
        {
            header->prev->next = header->next;
        }
        else if (m_head == header)
        {
            m_head = header->next;
        }

        if (header->next)
        {
            header->next->prev = header->prev;
        }

        if (m_activeAllocations > 0)
        {
            --m_activeAllocations;
        }
        if (m_activeBytes >= header->size)
        {
            m_activeBytes -= header->size;
        }
        else
        {
            m_activeBytes = 0;
        }

        header->frontCanary = FREED_CANARY;
        std::memset(ptr, DEAD_MEM_PATTERN, header->size);
        void* base = header->baseAddress;

        // DF_PROFILE_FREE_NAMED(ptr, GetMemoryTagName(header->tag));

        lock.unlock();

        if (base && m_heap)
        {
            HeapFree(static_cast<HANDLE>(m_heap), 0, base);
        }
    }

    size_t TrackedAllocator::dumpActiveAllocations() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        size_t count = 0;
        const AllocationHeader* curr = m_head;

        while (curr)
        {
            Log::Get().warn("Memory", "Active Allocation: ptr={} size={} tag={} file={}:{}",
                static_cast<const void*>(reinterpret_cast<const uint8_t*>(curr) + sizeof(AllocationHeader)),
                curr->size,
                GetMemoryTagName(curr->tag),
                curr->file ? curr->file : "Unknown",
                curr->line);
            curr = curr->next;
            ++count;
        }

        return count;
    }
}
