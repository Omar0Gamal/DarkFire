#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Platform/Window.h"
#include "Engine/RHI/IRHI.h"
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace df::runtime
{
	struct DF_API LoadingStageTiming
	{
		std::string name;
		double elapsedMs = 0.0;
		uint32_t itemCount = 0;
		bool active = false;
		bool completed = false;
	};

	class DF_API LoadingScreen
	{
	public:
		void begin(const std::string& projectName, df::platform::Window* window, df::rhi::IRHIDevice* device,
			df::rhi::ISwapChain* swapChain, bool imguiReady, bool visualEnabled);

		void update(float progress, const char* stageName, const char* detail, bool forcePresent = false);
		void finish();

		[[nodiscard]] bool isActive() const noexcept { return m_active; }
		[[nodiscard]] const std::vector<LoadingStageTiming>& getStages() const noexcept { return m_stages; }
		[[nodiscard]] double getTotalElapsedMs() const noexcept;

	private:
		void advanceTiming(const char* stageName);
		void presentFrame();
		void drawLoadingCard(float cardWidth);
		void drawStageBreakdown(double totalMs);

		bool m_active = false;
		bool m_visualEnabled = false;
		bool m_imguiReady = false;

		df::platform::Window* m_window = nullptr;
		df::rhi::IRHIDevice* m_device = nullptr;
		df::rhi::ISwapChain* m_swapChain = nullptr;

		std::string m_projectName;
		std::string m_currentStage;
		std::string m_currentDetail;
		float m_progress = 0.0f;

		std::chrono::steady_clock::time_point m_startTime{};
		std::chrono::steady_clock::time_point m_lastStageTick{};
		std::chrono::steady_clock::time_point m_lastPresentTime{};
		int m_activeStageIndex = -1;
		std::vector<LoadingStageTiming> m_stages;
	};
}
