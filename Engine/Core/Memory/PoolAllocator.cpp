#include "Engine/Core/Memory/PoolAllocator.h"
#include <algorithm>
#include <cstring>

namespace Core
{
    PoolAllocator::PoolAllocator(size_t blockSize, size_t blocksPerPage, size_t alignment)
        : m_userBlockSize(blockSize)
        , m_alignment(std::max(alignment, alignof(FreeNode)))
        , m_usedBlocks(0)
        , m_freeList(nullptr)
    {
        size_t minSize = std::max(blockSize, sizeof(FreeNode));
        m_actualBlockSize = PlatformMemory::AlignUp(minSize, m_alignment);

        size_t rawPageSize = m_actualBlockSize * std::max<size_t>(blocksPerPage, 1);
        m_pageSizeBytes = PlatformMemory::AlignUp(rawPageSize, PlatformMemory::GetPageSize());
        m_blocksPerPage = m_pageSizeBytes / m_actualBlockSize;

        // Preallocate initial page
        allocateNewPage();
    }

    PoolAllocator::~PoolAllocator()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (void* page : m_pages)
        {
            PlatformMemory::Release(page);
        }
        m_pages.clear();
        m_freeList = nullptr;
        m_usedBlocks = 0;
    }

    PoolAllocator::PoolAllocator(PoolAllocator&& other) noexcept
    {
        std::scoped_lock lock(m_mutex, other.m_mutex);
        m_userBlockSize = other.m_userBlockSize;
        m_alignment = other.m_alignment;
        m_actualBlockSize = other.m_actualBlockSize;
        m_blocksPerPage = other.m_blocksPerPage;
        m_pageSizeBytes = other.m_pageSizeBytes;
        m_usedBlocks = other.m_usedBlocks;
        m_freeList = other.m_freeList;
        m_pages = std::move(other.m_pages);

        other.m_freeList = nullptr;
        other.m_usedBlocks = 0;
    }

    PoolAllocator& PoolAllocator::operator=(PoolAllocator&& other) noexcept
    {
        if (this != &other)
        {
            std::scoped_lock lock(m_mutex, other.m_mutex);
            for (void* page : m_pages)
            {
                PlatformMemory::Release(page);
            }
            m_pages.clear();

            m_userBlockSize = other.m_userBlockSize;
            m_alignment = other.m_alignment;
            m_actualBlockSize = other.m_actualBlockSize;
            m_blocksPerPage = other.m_blocksPerPage;
            m_pageSizeBytes = other.m_pageSizeBytes;
            m_usedBlocks = other.m_usedBlocks;
            m_freeList = other.m_freeList;
            m_pages = std::move(other.m_pages);

            other.m_freeList = nullptr;
            other.m_usedBlocks = 0;
        }
        return *this;
    }

    void PoolAllocator::allocateNewPage()
    {
        void* page = PlatformMemory::Reserve(m_pageSizeBytes);
        DF_ASSERT(page != nullptr, "Failed to reserve page for PoolAllocator!");

        if (page)
        {
            PlatformMemory::Commit(page, m_pageSizeBytes);
            m_pages.push_back(page);

            uint8_t* bytePtr = static_cast<uint8_t*>(page);
            for (size_t i = 0; i < m_blocksPerPage; ++i)
            {
                FreeNode* node = reinterpret_cast<FreeNode*>(bytePtr + i * m_actualBlockSize);
                node->next = m_freeList;
                m_freeList = node;
            }
        }
    }

    void* PoolAllocator::allocate(size_t bytes, size_t alignment)
    {
        (void)bytes;
        (void)alignment;

        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_freeList)
        {
            allocateNewPage();
        }

        if (!m_freeList)
        {
            return nullptr;
        }

        FreeNode* node = m_freeList;
        m_freeList = m_freeList->next;
        ++m_usedBlocks;

        return node;
    }

    void PoolAllocator::deallocate(void* ptr, size_t bytes, size_t alignment)
    {
        (void)bytes;
        (void)alignment;

        if (!ptr)
        {
            return;
        }

        std::lock_guard<std::mutex> lock(m_mutex);

#if defined(DF_DEBUG)
        // Paint freed block with 0xDD before writing FreeNode*
        std::memset(ptr, 0xDD, m_actualBlockSize);
#endif

        FreeNode* node = static_cast<FreeNode*>(ptr);
        node->next = m_freeList;
        m_freeList = node;

        if (m_usedBlocks > 0)
        {
            --m_usedBlocks;
        }
    }

    void PoolAllocator::reset()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_freeList = nullptr;
        m_usedBlocks = 0;

        for (void* page : m_pages)
        {
            uint8_t* bytePtr = static_cast<uint8_t*>(page);
            for (size_t i = 0; i < m_blocksPerPage; ++i)
            {
                FreeNode* node = reinterpret_cast<FreeNode*>(bytePtr + i * m_actualBlockSize);
                node->next = m_freeList;
                m_freeList = node;
            }
        }
    }
}
