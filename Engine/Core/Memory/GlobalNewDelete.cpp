#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Profiling/Profiler.h"

#include <cstdlib>
#include <new>
#include <malloc.h>

#if !defined(DF_ASAN)

static thread_local bool t_inNewDelete = false;

void* operator new(size_t size)
{
    if (size == 0)
    {
        size = 1;
    }

    void* ptr = std::malloc(size);
    if (!ptr)
    {
        throw std::bad_alloc();
    }

    if (!t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _msize(ptr);
        if (actualSize == static_cast<size_t>(-1))
        {
            actualSize = size;
        }
        Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
        Core::MemorySystem::Get().recordAllocation(tag, actualSize);
        // DF_PROFILE_ALLOC(ptr, actualSize);
        t_inNewDelete = false;
    }

    return ptr;
}

void* operator new[](size_t size)
{
    return operator new(size);
}

void* operator new(size_t size, const std::nothrow_t&) noexcept
{
    if (size == 0)
    {
        size = 1;
    }

    void* ptr = std::malloc(size);
    if (ptr && !t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _msize(ptr);
        if (actualSize == static_cast<size_t>(-1))
        {
            actualSize = size;
        }
        Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
        Core::MemorySystem::Get().recordAllocation(tag, actualSize);
        // DF_PROFILE_ALLOC(ptr, actualSize);
        t_inNewDelete = false;
    }
    return ptr;
}

void* operator new[](size_t size, const std::nothrow_t& nothrowVal) noexcept
{
    return operator new(size, nothrowVal);
}

void operator delete(void* ptr) noexcept
{
    if (!ptr)
    {
        return;
    }

    if (!t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _msize(ptr);
        if (actualSize != static_cast<size_t>(-1))
        {
            Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
            Core::MemorySystem::Get().recordDeallocation(tag, actualSize);
        }
        // DF_PROFILE_FREE(ptr);
        t_inNewDelete = false;
    }

    std::free(ptr);
}

void operator delete[](void* ptr) noexcept
{
    operator delete(ptr);
}

void operator delete(void* ptr, size_t size) noexcept
{
    if (!ptr)
    {
        return;
    }

    if (!t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _msize(ptr);
        if (actualSize == static_cast<size_t>(-1))
        {
            actualSize = size;
        }
        Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
        Core::MemorySystem::Get().recordDeallocation(tag, actualSize);
        // DF_PROFILE_FREE(ptr);
        t_inNewDelete = false;
    }

    std::free(ptr);
}

void operator delete[](void* ptr, size_t size) noexcept
{
    operator delete(ptr, size);
}

void operator delete(void* ptr, const std::nothrow_t&) noexcept
{
    operator delete(ptr);
}

void operator delete[](void* ptr, const std::nothrow_t&) noexcept
{
    operator delete(ptr);
}

#if defined(__cpp_aligned_new)
void* operator new(size_t size, std::align_val_t al)
{
    if (size == 0)
    {
        size = 1;
    }

    size_t alignment = static_cast<size_t>(al);
    void* ptr = _aligned_malloc(size, alignment);
    if (!ptr)
    {
        throw std::bad_alloc();
    }

    if (!t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _aligned_msize(ptr, alignment, 0);
        if (actualSize == static_cast<size_t>(-1))
        {
            actualSize = size;
        }
        Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
        Core::MemorySystem::Get().recordAllocation(tag, actualSize);
        // DF_PROFILE_ALLOC(ptr, actualSize);
        t_inNewDelete = false;
    }

    return ptr;
}

void* operator new[](size_t size, std::align_val_t al)
{
    return operator new(size, al);
}

void* operator new(size_t size, std::align_val_t al, const std::nothrow_t&) noexcept
{
    if (size == 0)
    {
        size = 1;
    }

    size_t alignment = static_cast<size_t>(al);
    void* ptr = _aligned_malloc(size, alignment);
    if (ptr && !t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _aligned_msize(ptr, alignment, 0);
        if (actualSize == static_cast<size_t>(-1))
        {
            actualSize = size;
        }
        Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
        Core::MemorySystem::Get().recordAllocation(tag, actualSize);
        // DF_PROFILE_ALLOC(ptr, actualSize);
        t_inNewDelete = false;
    }
    return ptr;
}

void* operator new[](size_t size, std::align_val_t al, const std::nothrow_t& nothrowVal) noexcept
{
    return operator new(size, al, nothrowVal);
}

void operator delete(void* ptr, std::align_val_t al) noexcept
{
    if (!ptr)
    {
        return;
    }

    size_t alignment = static_cast<size_t>(al);
    if (!t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _aligned_msize(ptr, alignment, 0);
        if (actualSize != static_cast<size_t>(-1))
        {
            Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
            Core::MemorySystem::Get().recordDeallocation(tag, actualSize);
        }
        // DF_PROFILE_FREE(ptr);
        t_inNewDelete = false;
    }

    _aligned_free(ptr);
}

void operator delete[](void* ptr, std::align_val_t al) noexcept
{
    operator delete(ptr, al);
}

void operator delete(void* ptr, size_t size, std::align_val_t al) noexcept
{
    if (!ptr)
    {
        return;
    }

    size_t alignment = static_cast<size_t>(al);
    if (!t_inNewDelete)
    {
        t_inNewDelete = true;
        size_t actualSize = _aligned_msize(ptr, alignment, 0);
        if (actualSize == static_cast<size_t>(-1))
        {
            actualSize = size;
        }
        Core::MemoryTag tag = Core::MemorySystem::GetActiveTag();
        Core::MemorySystem::Get().recordDeallocation(tag, actualSize);
        // DF_PROFILE_FREE(ptr);
        t_inNewDelete = false;
    }

    _aligned_free(ptr);
}

void operator delete[](void* ptr, size_t size, std::align_val_t al) noexcept
{
    operator delete(ptr, size, al);
}
#endif // defined(__cpp_aligned_new)

#endif // !defined(DF_ASAN)
