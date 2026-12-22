#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Result.h"
#include <string>
#include <filesystem>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>

namespace df::editor
{
	class PackagingModal
	{
	public:
		PackagingModal();
		~PackagingModal(); // joins a running packaging job
		PackagingModal(const PackagingModal&) = delete;
		PackagingModal& operator=(const PackagingModal&) = delete;

		void open(const std::filesystem::path& projectPath);
		void draw();
		bool isOpen() const noexcept { return m_isOpen; }

	private:
		struct PackagingJob
		{
			std::filesystem::path projectPath;
			std::filesystem::path stagingDir;
			std::string configName;
			bool useCookCache = true;
		};

		// Runs dfcook to cook, pack and stage the project. Called on the packaging thread: it only reads the job
		// (a copy) and reports through setStatus / m_progress.
		Result<void, std::string> cookAndStage(const PackagingJob& job);

		void executePackaging();
		void setStatus(std::string message);
		std::string getStatus() const;

		bool m_isOpen = false;
		std::filesystem::path m_projectPath;
		std::string m_projectName;
		std::string m_outputDir = "Build";
		int m_configIndex = 0; // 0: Release, 1: Debug, 2: Dist
		bool m_useCookCache = true;

		// Shared with the packaging thread.
		std::atomic<bool> m_isPackaging{false};
		std::atomic<float> m_progress{0.0f};
		std::atomic<bool> m_packagingFinished{false};
		std::atomic<bool> m_packagingSuccess{false};
		mutable std::mutex m_statusMutex;
		std::string m_statusMessage = "Ready to package.";
		std::thread m_worker;

		std::string m_finalOutputDir;
	};
}
