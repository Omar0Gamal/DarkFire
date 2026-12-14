#include "Engine/Core/Memory/DoubleBufferedArena.h"

namespace Core
{
    DoubleBufferedArena::DoubleBufferedArena(size_t capacityPerBuffer)
        : m_arenas{ FrameArena(capacityPerBuffer), FrameArena(capacityPerBuffer) }
        , m_currentBuffer(0)
    {
    }

    void* DoubleBufferedArena::allocate(size_t bytes, size_t alignment)
    {
        return m_arenas[m_currentBuffer].allocate(bytes, alignment);
    }

    void DoubleBufferedArena::deallocate(void* ptr, size_t bytes, size_t alignment)
    {
        (void)ptr;
        (void)bytes;
        (void)alignment;
    }

    void DoubleBufferedArena::reset()
    {
        resetAll();
    }

    void DoubleBufferedArena::swapAndReset() noexcept
    {
        m_currentBuffer ^= 1;
        m_arenas[m_currentBuffer].reset();
    }

    void DoubleBufferedArena::resetAll() noexcept
    {
        m_arenas[0].reset();
        m_arenas[1].reset();
    }
}
