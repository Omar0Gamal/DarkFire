#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Profiling/Profiler.h"

#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
    #define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

namespace Core
{
    static thread_local MemoryTag t_tagStack[32];
    static thread_local uint32_t t_tagDepth = 0;

    ScopedMemoryTag::ScopedMemoryTag(MemoryTag tag)
    {
        MemorySystem::PushTag(tag);
    }

    ScopedMemoryTag::~ScopedMemoryTag()
    {
        MemorySystem::PopTag();
    }

    MemorySystem::MemorySystem() = default;

    MemorySystem& MemorySystem::Get() noexcept
    {
        static MemorySystem instance;
        return instance;
    }

    IAllocator& MemorySystem::GetGeneralAllocator() noexcept
    {
        return Get().m_trackedAllocator;
    }

    TrackedAllocator& MemorySystem::GetTrackedAllocator() noexcept
    {
        return Get().m_trackedAllocator;
    }

    void MemorySystem::PushTag(MemoryTag tag) noexcept
    {
        if (t_tagDepth < 32)
        {
            t_tagStack[t_tagDepth++] = tag;
        }
    }

    void MemorySystem::PopTag() noexcept
    {
        if (t_tagDepth > 0)
        {
            --t_tagDepth;
        }
    }

    MemoryTag MemorySystem::GetActiveTag() noexcept
    {
        return (t_tagDepth > 0) ? t_tagStack[t_tagDepth - 1] : MemoryTag::Default;
    }

    void MemorySystem::recordAllocation(MemoryTag tag, size_t bytes) noexcept
    {
        size_t idx = static_cast<size_t>(tag);
        if (idx >= static_cast<size_t>(MemoryTag::Count))
        {
            idx = 0;
        }

        std::lock_guard<std::mutex> lock(m_statsMutex);
        auto& s = m_stats[idx];
        s.activeBytes += bytes;
        if (s.activeBytes > s.peakBytes)
        {
            s.peakBytes = s.activeBytes;
        }
        s.totalAllocatedBytes += bytes;
        s.activeAllocationCount++;
        s.totalAllocationCount++;

        if (s.budgetBytes > 0 && s.activeBytes > s.budgetBytes)
        {
            Log::Get().warn("Memory", "Memory budget exceeded for tag {}: {} bytes active, budget {} bytes!",
                GetMemoryTagName(tag), s.activeBytes, s.budgetBytes);
        }
    }

    void MemorySystem::recordDeallocation(MemoryTag tag, size_t bytes) noexcept
    {
        size_t idx = static_cast<size_t>(tag);
        if (idx >= static_cast<size_t>(MemoryTag::Count))
        {
            idx = 0;
        }

        std::lock_guard<std::mutex> lock(m_statsMutex);
        auto& s = m_stats[idx];
        if (s.activeBytes >= bytes)
        {
            s.activeBytes -= bytes;
        }
        else
        {
            s.activeBytes = 0;
        }
        s.totalFreedBytes += bytes;
        if (s.activeAllocationCount > 0)
        {
            --s.activeAllocationCount;
        }
    }

    AllocationStats MemorySystem::getTagStats(MemoryTag tag) const noexcept
    {
        size_t idx = static_cast<size_t>(tag);
        if (idx >= static_cast<size_t>(MemoryTag::Count))
        {
            idx = 0;
        }

        std::lock_guard<std::mutex> lock(m_statsMutex);
        return m_stats[idx];
    }

    AllocationStats MemorySystem::getTotalStats() const noexcept
    {
        std::lock_guard<std::mutex> lock(m_statsMutex);
        AllocationStats total{};
        for (size_t i = 0; i < static_cast<size_t>(MemoryTag::Count); ++i)
        {
            total.activeBytes += m_stats[i].activeBytes;
            total.totalAllocatedBytes += m_stats[i].totalAllocatedBytes;
            total.totalFreedBytes += m_stats[i].totalFreedBytes;
            total.activeAllocationCount += m_stats[i].activeAllocationCount;
            total.totalAllocationCount += m_stats[i].totalAllocationCount;
            total.budgetBytes += m_stats[i].budgetBytes;
        }
        if (total.activeBytes > m_totalPeakBytes)
        {
            m_totalPeakBytes = total.activeBytes;
        }
        total.peakBytes = m_totalPeakBytes;
        return total;
    }

    void MemorySystem::setTagBudget(MemoryTag tag, size_t budgetBytes) noexcept
    {
        size_t idx = static_cast<size_t>(tag);
        if (idx < static_cast<size_t>(MemoryTag::Count))
        {
            std::lock_guard<std::mutex> lock(m_statsMutex);
            m_stats[idx].budgetBytes = budgetBytes;
        }
    }

    void* MemorySystem::allocate(size_t size, size_t alignment, const char* file, uint32_t line)
    {
        MemoryTag tag = GetActiveTag();
        recordAllocation(tag, size);
        void* ptr = m_trackedAllocator.allocateTracked(size, alignment, tag, file, line, true);
        return ptr;
    }

    void MemorySystem::deallocate(void* ptr) noexcept
    {
        if (!ptr)
        {
            return;
        }

        const uint8_t* bytePtr = static_cast<const uint8_t*>(ptr);
        const AllocationHeader* header = reinterpret_cast<const AllocationHeader*>(bytePtr - sizeof(AllocationHeader));
        size_t size = header->size;
        MemoryTag tag = header->tag;

        recordDeallocation(tag, size);
        m_trackedAllocator.deallocate(ptr);
    }

    size_t MemorySystem::DumpLeaks()
    {
        auto& sys = Get();
        const AllocationHeader* header = sys.m_trackedAllocator.getHead();
        if (!header)
        {
            Log::Get().info("Memory", "No memory leaks detected. All tracked allocations cleaned up!");
            return 0;
        }

        HANDLE process = GetCurrentProcess();
        SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
        SymInitialize(process, nullptr, TRUE);

        size_t leakCount = 0;
        size_t totalLeakedBytes = 0;
        const AllocationHeader* curr = header;
        while (curr)
        {
            ++leakCount;
            totalLeakedBytes += curr->size;
            curr = curr->next;
        }

        Log::Get().warn("Memory", "=======================================================================");
        Log::Get().warn("Memory", "      MEMORY LEAKS DETECTED: {} allocations, {} total bytes            ", leakCount, totalLeakedBytes);
        Log::Get().warn("Memory", "=======================================================================");

        curr = header;
        size_t index = 0;
        while (curr)
        {
            const void* userPtr = reinterpret_cast<const uint8_t*>(curr) + sizeof(AllocationHeader);
            Log::Get().warn("Memory", "[Leak #{}] Address: {} | Size: {} bytes | Tag: {} | Origin: {}:{}",
                index++,
                userPtr,
                curr->size,
                GetMemoryTagName(curr->tag),
                curr->file ? curr->file : "Unknown",
                curr->line);

            for (int f = 0; f < 6 && curr->callstack[f] != nullptr; ++f)
            {
                DWORD64 address = reinterpret_cast<DWORD64>(curr->callstack[f]);
                char buffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME * sizeof(TCHAR)] = {};
                PSYMBOL_INFO symbol = reinterpret_cast<PSYMBOL_INFO>(buffer);
                symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
                symbol->MaxNameLen = MAX_SYM_NAME;
                DWORD64 displacement = 0;

                if (SymFromAddr(process, address, &displacement, symbol))
                {
                    IMAGEHLP_LINE64 lineInfo = {};
                    lineInfo.SizeOfStruct = sizeof(IMAGEHLP_LINE64);
                    DWORD lineDisplacement = 0;
                    if (SymGetLineFromAddr64(process, address, &lineDisplacement, &lineInfo))
                    {
                        Log::Get().warn("Memory", "    [{}] {} ({}:{})", f, symbol->Name, lineInfo.FileName, lineInfo.LineNumber);
                    }
                    else
                    {
                        Log::Get().warn("Memory", "    [{}] {} + 0x{:X}", f, symbol->Name, displacement);
                    }
                }
                else
                {
                    Log::Get().warn("Memory", "    [{}] 0x{:016X}", f, address);
                }
            }

            curr = curr->next;
        }

        return leakCount;
    }
}
