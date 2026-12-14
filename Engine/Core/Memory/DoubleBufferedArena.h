#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Memory/FrameArena.h"
#include "Engine/Core/Memory/IAllocator.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace Core
{
    class DF_API DoubleBufferedArena : public IAllocator
    {
    public:
        explicit DoubleBufferedArena(size_t capacityPerBuffer = FrameArena::DEFAULT_CAPACITY);
        ~DoubleBufferedArena() override = default;

        DoubleBufferedArena(const DoubleBufferedArena&) = delete;
        DoubleBufferedArena& operator=(const DoubleBufferedArena&) = delete;

        DoubleBufferedArena(DoubleBufferedArena&&) noexcept = default;
        DoubleBufferedArena& operator=(DoubleBufferedArena&&) noexcept = default;

        void* allocate(size_t bytes, size_t alignment = alignof(std::max_align_t)) override;
        void deallocate(void* ptr, size_t bytes = 0, size_t alignment = alignof(std::max_align_t)) override;
        void reset() override;

        template <typename T, typename... Args>
        T* create(Args&&... args)
        {
            return m_arenas[m_currentBuffer].create<T>(std::forward<Args>(args)...);
        }

        template <typename T, typename... Args>
        T* Create(Args&&... args)
        {
            return create<T>(std::forward<Args>(args)...);
        }

        void swapAndReset() noexcept;
        void nextFrame() noexcept { swapAndReset(); }
        void flip() noexcept { swapAndReset(); }

        // PascalCase aliases
        void SwapAndReset() noexcept { swapAndReset(); }
        void NextFrame() noexcept { swapAndReset(); }
        void Flip() noexcept { swapAndReset(); }

        void resetAll() noexcept;
        void ResetAll() noexcept { resetAll(); }

        FrameArena& getCurrentArena() noexcept { return m_arenas[m_currentBuffer]; }
        const FrameArena& getCurrentArena() const noexcept { return m_arenas[m_currentBuffer]; }

        FrameArena& getPreviousArena() noexcept { return m_arenas[m_currentBuffer ^ 1]; }
        const FrameArena& getPreviousArena() const noexcept { return m_arenas[m_currentBuffer ^ 1]; }

        FrameArena& GetCurrentArena() noexcept { return getCurrentArena(); }
        const FrameArena& GetCurrentArena() const noexcept { return getCurrentArena(); }

        FrameArena& GetPreviousArena() noexcept { return getPreviousArena(); }
        const FrameArena& GetPreviousArena() const noexcept { return getPreviousArena(); }

        uint32_t getCurrentBufferIndex() const noexcept { return m_currentBuffer; }
        uint32_t GetCurrentBufferIndex() const noexcept { return m_currentBuffer; }

        std::pmr::memory_resource* resource() noexcept { return m_arenas[m_currentBuffer].resource(); }
        const std::pmr::memory_resource* resource() const noexcept { return m_arenas[m_currentBuffer].resource(); }

    private:
        FrameArena m_arenas[2];
        uint32_t m_currentBuffer = 0;
    };
}
