#include "Engine/Core/Memory/FrameArena.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <utility>

namespace df
{
	FrameArena::FrameArena(size_t capacity)
	{
		size_t pageSize = PlatformMemory::getPageSize();
		m_capacity = PlatformMemory::alignUp(capacity, pageSize);
		m_totalReserved = m_capacity + pageSize; // Extra page for hardware guard page

		m_buffer = static_cast<uint8_t*>(PlatformMemory::reserve(m_totalReserved));
		DF_ASSERT(m_buffer != nullptr, "Failed to reserve virtual memory for FrameArena!");

		if (m_buffer)
		{
			PlatformMemory::commit(m_buffer, m_capacity);
			m_committedBytes = m_capacity;
			m_guardPageAddress = m_buffer + m_capacity;

#if defined(DF_DEBUG) || defined(DF_PROFILE)
			PlatformMemory::setGuardPage(m_guardPageAddress);
#endif
		}
	}

	FrameArena::~FrameArena()
	{
		if (m_buffer)
		{
			PlatformMemory::release(m_buffer);
			m_buffer = nullptr;
		}
		m_guardPageAddress = nullptr;
		m_capacity = 0;
		m_totalReserved = 0;
		m_committedBytes = 0;
		m_used = 0;
		m_highWaterMark = 0;
	}

	FrameArena::FrameArena(FrameArena&& other) noexcept
		: m_buffer(other.m_buffer)
		, m_capacity(other.m_capacity)
		, m_totalReserved(other.m_totalReserved)
		, m_committedBytes(other.m_committedBytes)
		, m_used(other.m_used)
		, m_highWaterMark(other.m_highWaterMark)
		, m_guardPageAddress(other.m_guardPageAddress)
	{
		other.m_buffer = nullptr;
		other.m_capacity = 0;
		other.m_totalReserved = 0;
		other.m_committedBytes = 0;
		other.m_used = 0;
		other.m_highWaterMark = 0;
		other.m_guardPageAddress = nullptr;
	}

	FrameArena& FrameArena::operator=(FrameArena&& other) noexcept
	{
		if (this != &other)
		{
			if (m_buffer)
			{
				PlatformMemory::release(m_buffer);
			}

			m_buffer = other.m_buffer;
			m_capacity = other.m_capacity;
			m_totalReserved = other.m_totalReserved;
			m_committedBytes = other.m_committedBytes;
			m_used = other.m_used;
			m_highWaterMark = other.m_highWaterMark;
			m_guardPageAddress = other.m_guardPageAddress;

			other.m_buffer = nullptr;
			other.m_capacity = 0;
			other.m_totalReserved = 0;
			other.m_committedBytes = 0;
			other.m_used = 0;
			other.m_highWaterMark = 0;
			other.m_guardPageAddress = nullptr;
		}
		return *this;
	}

	void* FrameArena::allocate(size_t bytes, size_t alignment)
	{
		if (bytes == 0)
		{
			return nullptr;
		}
		void* p = tryAllocate(bytes, alignment);
		DF_ASSERT(p != nullptr, "FrameArena out of memory! Capacity exceeded.");
		return p;
	}

	void* FrameArena::do_allocate(size_t bytes, size_t alignment)
	{
		if (void* p = tryAllocate(bytes == 0 ? 1 : bytes, alignment))
		{
			return p;
		}
		if (m_overflowAllocations++ == 0)
		{
			DF_LOG_WARN("Memory", "FrameArena exhausted ({} of {} bytes used); falling back to the heap.", m_used,
				m_capacity);
		}
		return std::pmr::new_delete_resource()->allocate(bytes == 0 ? 1 : bytes, alignment);
	}

	void FrameArena::do_deallocate(void* ptr, size_t bytes, size_t alignment)
	{
		if (ptr && !owns(ptr))
		{
			std::pmr::new_delete_resource()->deallocate(ptr, bytes == 0 ? 1 : bytes, alignment);
		}
	}

	void* FrameArena::tryAllocate(size_t bytes, size_t alignment) noexcept
	{
		DF_ASSERT(alignment > 0 && (alignment & (alignment - 1)) == 0, "Alignment must be a power of 2!");
		if (!m_buffer)
		{
			return nullptr;
		}

		uintptr_t currentPtr = reinterpret_cast<uintptr_t>(m_buffer + m_used);
		uintptr_t alignedPtr = (currentPtr + (alignment - 1)) & ~(alignment - 1);
		size_t padding = static_cast<size_t>(alignedPtr - currentPtr);
		size_t totalBytes = bytes + padding;

		if (m_used + totalBytes > m_capacity)
		{
			return nullptr;
		}

		m_used += totalBytes;
		if (m_used > m_highWaterMark)
		{
			m_highWaterMark = m_used;
		}

		return reinterpret_cast<void*>(alignedPtr);
	}

	void FrameArena::deallocate(void* ptr, size_t bytes, size_t alignment)
	{
		// Linear allocator: individual frees are no-ops
		(void)ptr;
		(void)bytes;
		(void)alignment;
	}

	void FrameArena::reset()
	{
		m_used = 0;
	}
}
