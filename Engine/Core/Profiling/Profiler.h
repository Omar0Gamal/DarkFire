#pragma once

#include <cstddef>
#include <cstdint>

// Forward declare DF_API if Defines.h hasn't completed yet
#ifndef DF_API
#if defined(DF_STATIC)
#define DF_API
#elif defined(DF_BUILD_DLL)
#define DF_API __declspec(dllexport)
#else
#define DF_API __declspec(dllimport)
#endif
#endif

namespace Core
{
	class DF_API Profiler
	{
	public:
		static void MarkFrame(const char* name = nullptr) noexcept;
		static void TraceAlloc(const void* ptr, size_t size) noexcept;
		static void TraceFree(const void* ptr) noexcept;
		static void TraceAllocNamed(const void* ptr, size_t size, const char* name) noexcept;
		static void TraceFreeNamed(const void* ptr, const char* name) noexcept;
		static void SetThreadName(const char* name) noexcept;
		static void Plot(const char* name, int64_t val) noexcept;
		static void PlotFloat(const char* name, double val) noexcept;
		static void Message(const char* text, size_t size) noexcept;
		static void MessageColor(const char* text, size_t size, uint32_t color) noexcept;
		static bool IsConnected() noexcept;
		static bool WaitForConnection(uint32_t timeoutMs = 2000) noexcept;

		// PascalCase and camelCase aliases
		static void markFrame(const char* name = nullptr) noexcept { MarkFrame(name); }
		static void traceAlloc(const void* ptr, size_t size) noexcept { TraceAlloc(ptr, size); }
		static void traceFree(const void* ptr) noexcept { TraceFree(ptr); }
		static void traceAllocNamed(const void* ptr, size_t size, const char* name) noexcept
		{
			TraceAllocNamed(ptr, size, name);
		}
		static void traceFreeNamed(const void* ptr, const char* name) noexcept { TraceFreeNamed(ptr, name); }
		static void setThreadName(const char* name) noexcept { SetThreadName(name); }
		static void plot(const char* name, int64_t val) noexcept { Plot(name, val); }
		static void plotFloat(const char* name, double val) noexcept { PlotFloat(name, val); }
		static void message(const char* text, size_t size) noexcept { Message(text, size); }
		static void messageColor(const char* text, size_t size, uint32_t color) noexcept
		{
			MessageColor(text, size, color);
		}
		static bool isConnected() noexcept { return IsConnected(); }
		static bool waitForConnection(uint32_t timeoutMs = 2000) noexcept { return WaitForConnection(timeoutMs); }
	};

	class DF_API ScopedZone
	{
	public:
		ScopedZone(const char* name, const char* function, const char* file, uint32_t line,
			uint32_t color = 0) noexcept;
		~ScopedZone() noexcept;
		ScopedZone(const ScopedZone&) = delete;
		ScopedZone& operator=(const ScopedZone&) = delete;
		ScopedZone(ScopedZone&&) = delete;
		ScopedZone& operator=(ScopedZone&&) = delete;

	private:
		uint32_t m_id = 0;
		int32_t m_active = 0;
	};

	using ScopedProfileZone = ScopedZone;
}

// Macro helpers
#define DF_PROFILE_CONCAT_INNER(a, b) a##b
#define DF_PROFILE_CONCAT(a, b)       DF_PROFILE_CONCAT_INNER(a, b)

// Profiling Macros
#ifndef DF_PROFILE_FRAME
#define DF_PROFILE_FRAME(name) ::Core::Profiler::MarkFrame(name)
#endif

#if defined(TRACY_ENABLE)
#define DF_PROFILE_SCOPE(name)                                                                                         \
	::Core::ScopedZone DF_PROFILE_CONCAT(_df_zone_, __LINE__)(name, __FUNCTION__, __FILE__, __LINE__, 0)
#define DF_PROFILE_SCOPE_COLOR(name, color)                                                                            \
	::Core::ScopedZone DF_PROFILE_CONCAT(_df_zone_, __LINE__)(name, __FUNCTION__, __FILE__, __LINE__, color)
#define DF_PROFILE_FUNCTION()                                                                                          \
	::Core::ScopedZone DF_PROFILE_CONCAT(_df_zone_, __LINE__)(__FUNCTION__, __FUNCTION__, __FILE__, __LINE__, 0)
#else
#define DF_PROFILE_SCOPE(name)              ((void)0)
#define DF_PROFILE_SCOPE_COLOR(name, color) ((void)0)
#define DF_PROFILE_FUNCTION()               ((void)0)
#endif

#ifndef DF_PROFILE_ALLOC
#define DF_PROFILE_ALLOC(ptr, size) ::Core::Profiler::TraceAlloc(ptr, size)
#endif

#ifndef DF_PROFILE_FREE
#define DF_PROFILE_FREE(ptr) ::Core::Profiler::TraceFree(ptr)
#endif

#ifndef DF_PROFILE_ALLOC_NAMED
#define DF_PROFILE_ALLOC_NAMED(ptr, size, name) ::Core::Profiler::TraceAllocNamed(ptr, size, name)
#endif

#ifndef DF_PROFILE_FREE_NAMED
#define DF_PROFILE_FREE_NAMED(ptr, name) ::Core::Profiler::TraceFreeNamed(ptr, name)
#endif

#ifndef DF_PROFILE_THREAD
#define DF_PROFILE_THREAD(name) ::Core::Profiler::SetThreadName(name)
#endif

#ifndef DF_PROFILE_PLOT
#define DF_PROFILE_PLOT(name, val) ::Core::Profiler::Plot(name, val)
#endif

#ifndef DF_PROFILE_PLOT_FLOAT
#define DF_PROFILE_PLOT_FLOAT(name, val) ::Core::Profiler::PlotFloat(name, val)
#endif

#ifndef DF_PROFILE_MESSAGE
#define DF_PROFILE_MESSAGE(text, size) ::Core::Profiler::Message(text, size)
#endif

#ifndef DF_PROFILE_MESSAGE_COLOR
#define DF_PROFILE_MESSAGE_COLOR(text, size, color) ::Core::Profiler::MessageColor(text, size, color)
#endif
