#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/IAllocator.h"
#include "Engine/Core/Memory/PlatformMemory.h"

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace df
{
	class DF_API FrameArena : public IAllocator
	{
	public:
		static constexpr size_t DEFAULT_CAPACITY = 16 * 1024 * 1024; // 16 MB
		static constexpr size_t DX12_CONSTANT_BUFFER_ALIGNMENT = 256;
		static constexpr size_t DX12_TEXTURE_PITCH_ALIGNMENT = 512;

		explicit FrameArena(size_t capacity = DEFAULT_CAPACITY);
		~FrameArena() override;

		FrameArena(const FrameArena&) = delete;
		FrameArena& operator=(const FrameArena&) = delete;

		FrameArena(FrameArena&& other) noexcept;
		FrameArena& operator=(FrameArena&& other) noexcept;

		void* allocate(size_t bytes, size_t alignment = alignof(std::max_align_t)) override;
		void deallocate(void* ptr, size_t bytes = 0, size_t alignment = alignof(std::max_align_t)) override;
		void reset() override;

		template<typename T, typename... Args>
		T* create(Args&&... args)
		{
			static_assert(std::is_trivially_destructible_v<T>,
				"FrameArena does not call destructors! T must be trivially destructible.");
			void* mem = allocate(sizeof(T), alignof(T));
			if (!mem)
			{
				return nullptr;
			}
			return ::new (mem) T(std::forward<Args>(args)...);
		}

		// Rewind point for work that runs several times per frame (physics substeps, rollback ticks). Everything
		// allocated after the mark must be dead before rewind().
		size_t getMark() const noexcept { return m_used; }
		void rewind(size_t mark) noexcept
		{
			if (mark <= m_used) m_used = mark;
		}

		class ScopedMark
		{
		public:
			explicit ScopedMark(FrameArena& arena) noexcept
				: m_arena(arena)
				, m_mark(arena.getMark())
			{
			}
			~ScopedMark() { m_arena.rewind(m_mark); }
			ScopedMark(const ScopedMark&) = delete;
			ScopedMark& operator=(const ScopedMark&) = delete;

		private:
			FrameArena& m_arena;
			size_t m_mark;
		};

		bool owns(const void* ptr) const noexcept
		{
			const auto* p = static_cast<const uint8_t*>(ptr);
			return m_buffer && p >= m_buffer && p < m_buffer + m_capacity;
		}
		size_t getOverflowAllocationCount() const noexcept { return m_overflowAllocations; }

		size_t getUsedBytes() const noexcept { return m_used; }
		size_t getHighWaterMark() const noexcept { return m_highWaterMark; }
		size_t getCapacity() const noexcept { return m_capacity; }
		size_t getCommittedBytes() const noexcept { return m_committedBytes; }
		void* getGuardPageAddress() const noexcept { return m_guardPageAddress; }
		uint8_t* getBuffer() noexcept { return m_buffer; }
		const uint8_t* getBuffer() const noexcept { return m_buffer; }

	protected:
		// std::pmr requires a non-null result: when the arena is full the request is served by the heap (and
		// do_deallocate gives it back), so pmr containers never write through nullptr.
		void* do_allocate(size_t bytes, size_t alignment) override;
		void do_deallocate(void* ptr, size_t bytes, size_t alignment) override;

	private:
		void* tryAllocate(size_t bytes, size_t alignment) noexcept;

		uint8_t* m_buffer = nullptr;
		size_t m_overflowAllocations = 0;
		size_t m_capacity = 0;
		size_t m_totalReserved = 0;
		size_t m_committedBytes = 0;
		size_t m_used = 0;
		size_t m_highWaterMark = 0;
		void* m_guardPageAddress = nullptr;
	};
}
