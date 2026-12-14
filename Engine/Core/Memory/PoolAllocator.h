#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/IAllocator.h"
#include "Engine/Core/Memory/PlatformMemory.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <new>
#include <utility>
#include <vector>

namespace Core
{
    class DF_API PoolAllocator : public IAllocator
    {
    public:
        PoolAllocator(size_t blockSize, size_t blocksPerPage, size_t alignment = alignof(std::max_align_t));
        ~PoolAllocator() override;

        PoolAllocator(const PoolAllocator&) = delete;
        PoolAllocator& operator=(const PoolAllocator&) = delete;

        PoolAllocator(PoolAllocator&& other) noexcept;
        PoolAllocator& operator=(PoolAllocator&& other) noexcept;

        void* allocate(size_t bytes = 0, size_t alignment = alignof(std::max_align_t)) override;
        void deallocate(void* ptr, size_t bytes = 0, size_t alignment = alignof(std::max_align_t)) override;
        void reset() override;

        template <typename T, typename... Args>
        T* create(Args&&... args)
        {
            DF_ASSERT(sizeof(T) <= m_actualBlockSize, "Type T is larger than PoolAllocator block size!");
            void* mem = allocate(sizeof(T), alignof(T));
            if (!mem)
            {
                return nullptr;
            }
            return ::new (mem) T(std::forward<Args>(args)...);
        }

        template <typename T>
        void destroy(T* ptr)
        {
            if (ptr)
            {
                ptr->~T();
                deallocate(ptr, sizeof(T), alignof(T));
            }
        }

        template <typename T, typename... Args>
        T* Create(Args&&... args)
        {
            return create<T>(std::forward<Args>(args)...);
        }

        template <typename T>
        void Destroy(T* ptr)
        {
            destroy<T>(ptr);
        }

        size_t getBlockSize() const noexcept { return m_actualBlockSize; }
        size_t getBlocksPerPage() const noexcept { return m_blocksPerPage; }
        size_t getUsedBlocks() const noexcept { return m_usedBlocks; }
        size_t getTotalBlocks() const noexcept { return m_pages.size() * m_blocksPerPage; }
        size_t getPageCount() const noexcept { return m_pages.size(); }

        // PascalCase aliases
        size_t GetBlockSize() const noexcept { return getBlockSize(); }
        size_t GetBlocksPerPage() const noexcept { return getBlocksPerPage(); }
        size_t GetUsedBlocks() const noexcept { return getUsedBlocks(); }
        size_t GetTotalBlocks() const noexcept { return getTotalBlocks(); }
        size_t GetPageCount() const noexcept { return getPageCount(); }

    private:
        struct FreeNode
        {
            FreeNode* next = nullptr;
        };

        void allocateNewPage();

        size_t m_userBlockSize = 0;
        size_t m_alignment = alignof(std::max_align_t);
        size_t m_actualBlockSize = 0;
        size_t m_blocksPerPage = 0;
        size_t m_pageSizeBytes = 0;
        size_t m_usedBlocks = 0;

        FreeNode* m_freeList = nullptr;
        std::vector<void*> m_pages;
        std::mutex m_mutex;
    };
}
