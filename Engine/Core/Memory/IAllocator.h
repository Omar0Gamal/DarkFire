#pragma once

#include "Engine/Core/Defines.h"
#include <cstddef>
#include <cstdint>
#include <memory_resource>

namespace Core
{
#if defined(_MSC_VER)
    #pragma warning(push)
    #pragma warning(disable : 4275)
#endif
    class DF_API IAllocator : public std::pmr::memory_resource
    {
    public:
        ~IAllocator() override = default;

        virtual void* allocate(size_t bytes, size_t alignment = alignof(std::max_align_t)) = 0;
        virtual void deallocate(void* ptr, size_t bytes = 0, size_t alignment = alignof(std::max_align_t)) = 0;
        virtual void reset() {}

        std::pmr::memory_resource* resource() noexcept { return this; }
        const std::pmr::memory_resource* resource() const noexcept { return this; }

        // PascalCase aliases
        void* Allocate(size_t bytes, size_t alignment = alignof(std::max_align_t)) { return allocate(bytes, alignment); }
        void Deallocate(void* ptr, size_t bytes = 0, size_t alignment = alignof(std::max_align_t)) { deallocate(ptr, bytes, alignment); }
        void Reset() { reset(); }
        std::pmr::memory_resource* Resource() noexcept { return resource(); }
        const std::pmr::memory_resource* Resource() const noexcept { return resource(); }

    protected:
        void* do_allocate(size_t bytes, size_t alignment) override
        {
            return allocate(bytes, alignment);
        }

        void do_deallocate(void* ptr, size_t bytes, size_t alignment) override
        {
            deallocate(ptr, bytes, alignment);
        }

        bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
        {
            return this == &other;
        }
    };
#if defined(_MSC_VER)
    #pragma warning(pop)
#endif
}
