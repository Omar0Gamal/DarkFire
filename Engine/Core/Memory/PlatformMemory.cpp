#include "Engine/Core/Memory/PlatformMemory.h"

#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
    #define NOMINMAX
#endif
#include <windows.h>

namespace Core
{
    static size_t s_pageSize = 0;
    static size_t s_allocGranularity = 0;

    static void InitSystemInfo() noexcept
    {
        if (s_pageSize == 0)
        {
            SYSTEM_INFO si;
            GetSystemInfo(&si);
            s_pageSize = static_cast<size_t>(si.dwPageSize);
            s_allocGranularity = static_cast<size_t>(si.dwAllocationGranularity);
        }
    }

    size_t PlatformMemory::GetPageSize() noexcept
    {
        if (s_pageSize == 0)
        {
            InitSystemInfo();
        }
        return s_pageSize;
    }

    size_t PlatformMemory::GetAllocationGranularity() noexcept
    {
        if (s_allocGranularity == 0)
        {
            InitSystemInfo();
        }
        return s_allocGranularity;
    }

    void* PlatformMemory::Reserve(size_t bytes) noexcept
    {
        if (bytes == 0)
        {
            return nullptr;
        }
        return VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_READWRITE);
    }

    bool PlatformMemory::Commit(void* ptr, size_t bytes) noexcept
    {
        if (!ptr || bytes == 0)
        {
            return false;
        }
        return VirtualAlloc(ptr, bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr;
    }

    void PlatformMemory::Decommit(void* ptr, size_t bytes) noexcept
    {
        if (!ptr || bytes == 0)
        {
            return;
        }
        VirtualFree(ptr, bytes, MEM_DECOMMIT);
    }

    void PlatformMemory::Release(void* ptr) noexcept
    {
        if (!ptr)
        {
            return;
        }
        VirtualFree(ptr, 0, MEM_RELEASE);
    }

    bool PlatformMemory::SetGuardPage(void* addressAfterBuffer) noexcept
    {
        if (!addressAfterBuffer)
        {
            return false;
        }

        size_t pageSize = GetPageSize();
        void* result = VirtualAlloc(addressAfterBuffer, pageSize, MEM_COMMIT, PAGE_NOACCESS);
        if (!result)
        {
            DWORD oldProtect = 0;
            return VirtualProtect(addressAfterBuffer, pageSize, PAGE_NOACCESS, &oldProtect) != FALSE;
        }
        return true;
    }

    bool PlatformMemory::TestGuardPageFault(void* guardPageAddress) noexcept
    {
        if (!guardPageAddress)
        {
            return false;
        }

        __try
        {
            *reinterpret_cast<volatile uint8_t*>(guardPageAddress) = 0xFF;
            return false;
        }
        __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
        {
            return true;
        }
    }
}
