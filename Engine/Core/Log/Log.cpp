#include "Engine/Core/Log/Log.h"
#include <iostream>
#include <fstream>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <windows.h>

namespace Core
{
	namespace
	{
		const char* levelToString(LogLevel level)
		{
			switch (level)
			{
				case LogLevel::Trace:
					return "TRACE";
				case LogLevel::Info:
					return "INFO";
				case LogLevel::Warn:
					return "WARN";
				case LogLevel::Error:
					return "ERROR";
				case LogLevel::Fatal:
					return "FATAL";
				default:
					return "UNKNOWN";
			}
		}

		std::string getCurrentTimestamp()
		{
			auto now = std::chrono::system_clock::now();
			auto time = std::chrono::system_clock::to_time_t(now);
			auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
			tm localTm;
			localtime_s(&localTm, &time);
			char buf[64];
			std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03lld", localTm.tm_hour, localTm.tm_min, localTm.tm_sec,
				static_cast<long long>(ms.count()));
			return std::string(buf);
		}
	}

	Log::Log()
	{
		m_ringBuffer.resize(RING_CAPACITY);

		// Log next to the executable (<exeDir>/Logs/DarkFire.log), never into the working directory,
		// so running tools from the repo root doesn't litter it. Falls back to %TEMP% if not writable.
		std::error_code ec;
		const std::filesystem::path fallbackDir = std::filesystem::temp_directory_path(ec) / "DarkFire" / "Logs";
		std::filesystem::path logDir = fallbackDir;
#if defined(_WIN32)
		char exePath[MAX_PATH];
		if (GetModuleFileNameA(nullptr, exePath, MAX_PATH) > 0)
		{
			std::string exeName = exePath;
			if (exeName.find("Tests.exe") != std::string::npos)
			{
				return;
			}
			logDir = std::filesystem::path(exePath).parent_path() / "Logs";
		}
#endif
		std::filesystem::create_directories(logDir, ec);
		m_logFile.open(logDir / "DarkFire.log", std::ios::app);
		if (!m_logFile.is_open() && logDir != fallbackDir)
		{
			std::filesystem::create_directories(fallbackDir, ec);
			m_logFile.open(fallbackDir / "DarkFire.log", std::ios::app);
		}
	}

	Log::~Log()
	{
		if (m_logFile.is_open())
		{
			m_logFile.flush();
			m_logFile.close();
		}
	}

	Log& Log::get()
	{
		static Log s_instance;
		return s_instance;
	}

	void Log::logInternal(LogLevel level, std::string_view category, std::string message)
	{
		std::lock_guard<std::mutex> lock(m_mutex);

		std::string timeStr = getCurrentTimestamp();
		std::string catStr(category);

		// Format output line: [HH:MM:SS.mmm] [LEVEL] [Category] message\n
		std::string formatted = std::format("[{}] [{}] [{}] {}\n", timeStr, levelToString(level), catStr, message);

		uint32_t profilerColor = 0;
		bool emitProfiler = false;
		if (level == LogLevel::Error || level == LogLevel::Fatal)
		{
			profilerColor = 0xFF4444;
			emitProfiler = true;
		}
		else if (level == LogLevel::Warn)
		{
			profilerColor = 0xFFBB33;
			emitProfiler = true;
		}
		else if (level == LogLevel::Info)
		{
			profilerColor = 0x66CCFF;
			emitProfiler = true;
		}

		if (emitProfiler)
		{
			DF_PROFILE_MESSAGE_COLOR(formatted.c_str(), formatted.size(), profilerColor);
		}

		// 1. Stdout
		std::cout << formatted;

		// 2. OutputDebugStringA for Visual Studio output window
		OutputDebugStringA(formatted.c_str());

		// 3. File sink (append)
		if (m_logFile.is_open())
		{
			m_logFile << formatted;
			if (level >= LogLevel::Warn)
			{
				m_logFile.flush();
			}
		}

		// 4. Ring buffer sink
		m_ringBuffer[m_ringHead] = LogMessage{level, std::move(catStr), std::move(message), std::move(timeStr)};
		m_ringHead = (m_ringHead + 1) % RING_CAPACITY;
		if (m_ringHead == 0)
		{
			m_ringFull = true;
		}
	}

	std::vector<LogMessage> Log::getRecentMessages(size_t maxCount)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		std::vector<LogMessage> result;
		size_t total = m_ringFull ? RING_CAPACITY : m_ringHead;
		size_t count = std::min(maxCount, total);
		result.reserve(count);

		size_t startIndex = (m_ringHead + RING_CAPACITY - count) % RING_CAPACITY;
		for (size_t i = 0; i < count; ++i)
		{
			size_t idx = (startIndex + i) % RING_CAPACITY;
			result.push_back(m_ringBuffer[idx]);
		}
		return result;
	}

	void Log::clear()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_ringBuffer.assign(RING_CAPACITY, LogMessage{});
		m_ringHead = 0;
		m_ringFull = false;
	}

	void reportAssertionFailure(const char* expr, const char* msg, const char* file, int line)
	{
		Log::get().fatal("Assert", "ASSERTION FAILED: {} | {} ({}:{})", expr, msg, file, line);
	}

	void reportVerifyFailure(const char* expr, const char* msg, const char* file, int line)
	{
		Log::get().error("Verify", "VERIFY FAILED: {} | {} ({}:{})", expr, msg, file, line);
	}
}
