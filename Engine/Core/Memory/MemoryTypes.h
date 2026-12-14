#pragma once

#include "Engine/Core/Defines.h"
#include <cstddef>
#include <cstdint>

namespace Core
{
    enum class MemoryTag : uint8_t
    {
        Default = 0,
        Core,
        Renderer,
        Physics,
        Audio,
        ECS,
        UI,
        Count
    };

    constexpr const char* GetMemoryTagName(MemoryTag tag) noexcept
    {
        switch (tag)
        {
            case MemoryTag::Default:  return "Default";
            case MemoryTag::Core:     return "Core";
            case MemoryTag::Renderer: return "Renderer";
            case MemoryTag::Physics:  return "Physics";
            case MemoryTag::Audio:    return "Audio";
            case MemoryTag::ECS:      return "ECS";
            case MemoryTag::UI:       return "UI";
            case MemoryTag::Count:    return "Count";
            default:                  return "Unknown";
        }
    }

    constexpr const char* getMemoryTagName(MemoryTag tag) noexcept
    {
        return GetMemoryTagName(tag);
    }

    struct AllocationStats
    {
        size_t activeBytes = 0;
        size_t peakBytes = 0;
        size_t totalAllocatedBytes = 0;
        size_t totalFreedBytes = 0;
        uint64_t activeAllocationCount = 0;
        uint64_t totalAllocationCount = 0;
        size_t budgetBytes = 0;
    };

    class DF_API ScopedMemoryTag
    {
    public:
        explicit ScopedMemoryTag(MemoryTag tag);
        ~ScopedMemoryTag();

        ScopedMemoryTag(const ScopedMemoryTag&) = delete;
        ScopedMemoryTag& operator=(const ScopedMemoryTag&) = delete;
        ScopedMemoryTag(ScopedMemoryTag&&) = delete;
        ScopedMemoryTag& operator=(ScopedMemoryTag&&) = delete;
    };
}

#define DF_CONCAT_IMPL(a, b) a##b
#define DF_CONCAT(a, b) DF_CONCAT_IMPL(a, b)

#ifndef DF_SCOPED_MEMORY_TAG
    #define DF_SCOPED_MEMORY_TAG(tag) ::Core::ScopedMemoryTag DF_CONCAT(_df_scoped_mem_tag_, __LINE__)(tag)
#endif
