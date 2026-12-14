#include "Engine/Core/Profiling/Profiler.h"

#include <chrono>
#include <cstring>
#include <thread>

#if defined(TRACY_ENABLE)
	#include "tracy/Tracy.hpp"
	#include "tracy/TracyC.h"
#endif

namespace Core
{
	void Profiler::MarkFrame(const char* name) noexcept
	{
#if defined(TRACY_ENABLE)
		if (name && std::strcmp(name, "MainFrame") != 0)
		{
			FrameMarkNamed(name);
		}
		else
		{
			FrameMark;
		}
#else
		(void)name;
#endif
	}

	void Profiler::TraceAlloc(const void* ptr, size_t size) noexcept
	{
#if defined(TRACY_ENABLE)
		TracyAlloc(ptr, size);
#else
		(void)ptr;
		(void)size;
#endif
	}

	void Profiler::TraceFree(const void* ptr) noexcept
	{
#if defined(TRACY_ENABLE)
		TracyFree(ptr);
#else
		(void)ptr;
#endif
	}

	void Profiler::TraceAllocNamed(const void* ptr, size_t size, const char* name) noexcept
	{
#if defined(TRACY_ENABLE)
		TracyAllocN(ptr, size, name);
#else
		(void)ptr;
		(void)size;
		(void)name;
#endif
	}

	void Profiler::TraceFreeNamed(const void* ptr, const char* name) noexcept
	{
#if defined(TRACY_ENABLE)
		TracyFreeN(ptr, name);
#else
		(void)ptr;
		(void)name;
#endif
	}

	void Profiler::SetThreadName(const char* name) noexcept
	{
#if defined(TRACY_ENABLE)
		tracy::SetThreadName(name);
#else
		(void)name;
#endif
	}

	void Profiler::Plot(const char* name, int64_t val) noexcept
	{
#if defined(TRACY_ENABLE)
		TracyPlot(name, val);
#else
		(void)name;
		(void)val;
#endif
	}

	void Profiler::PlotFloat(const char* name, double val) noexcept
	{
#if defined(TRACY_ENABLE)
		TracyPlot(name, val);
#else
		(void)name;
		(void)val;
#endif
	}

	void Profiler::Message(const char* text, size_t size) noexcept
	{
#if defined(TRACY_ENABLE)
		if (text)
		{
			TracyMessage(text, size);
		}
#else
		(void)text;
		(void)size;
#endif
	}

	void Profiler::MessageColor(const char* text, size_t size, uint32_t color) noexcept
	{
#if defined(TRACY_ENABLE)
		if (text)
		{
			TracyMessageC(text, size, color);
		}
#else
		(void)text;
		(void)size;
		(void)color;
#endif
	}

	bool Profiler::IsConnected() noexcept
	{
#if defined(TRACY_ENABLE)
		return ___tracy_connected() != 0;
#else
		return false;
#endif
	}

	bool Profiler::WaitForConnection(uint32_t timeoutMs) noexcept
	{
#if defined(TRACY_ENABLE)
		if (IsConnected())
		{
			return true;
		}
		const auto start = std::chrono::steady_clock::now();
		while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() < timeoutMs)
		{
			if (IsConnected())
			{
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return IsConnected();
#else
		(void)timeoutMs;
		return false;
#endif
	}

	ScopedZone::ScopedZone(const char* name, const char* function, const char* file, uint32_t line, uint32_t color) noexcept
	{
#if defined(TRACY_ENABLE)
		const char* safeFile = file ? file : "";
		const char* safeFunc = function ? function : "";
		const char* safeName = name ? name : "";
		const size_t fileLen = std::strlen(safeFile);
		const size_t funcLen = std::strlen(safeFunc);
		const size_t nameLen = std::strlen(safeName);

		const uint64_t srcloc = ___tracy_alloc_srcloc_name(
			line,
			safeFile,
			fileLen,
			safeFunc,
			funcLen,
			safeName,
			nameLen,
			color
		);
		TracyCZoneCtx ctx = ___tracy_emit_zone_begin_alloc(srcloc, 1);
		m_id = ctx.id;
		m_active = ctx.active;
#else
		(void)name;
		(void)function;
		(void)file;
		(void)line;
		(void)color;
#endif
	}

	ScopedZone::~ScopedZone() noexcept
	{
#if defined(TRACY_ENABLE)
		if (m_active != 0)
		{
			___tracy_emit_zone_end(TracyCZoneCtx{ m_id, m_active });
		}
#endif
	}
}
