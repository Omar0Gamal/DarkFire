#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Math/Math.h"

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <algorithm>
#include <cstdio>

namespace df::runtime
{
	void LoadingScreen::begin(const std::string& projectName, df::platform::Window* window, df::rhi::IRHIDevice* device,
		df::rhi::ISwapChain* swapChain, bool imguiReady, bool visualEnabled)
	{
		if (m_active)
		{
			return;
		}

		m_active = true;
		m_projectName = projectName;
		m_window = window;
		m_device = device;
		m_swapChain = swapChain;
		m_imguiReady = imguiReady;
		m_visualEnabled =
			visualEnabled && imguiReady && (swapChain != nullptr) && (device != nullptr) && (window != nullptr);
		m_progress = 0.0f;
		m_currentStage.clear();
		m_currentDetail.clear();
		m_stages.clear();
		m_activeStageIndex = -1;

		const auto now = std::chrono::steady_clock::now();
		m_startTime = now;
		m_lastStageTick = now;
		m_lastPresentTime = now - std::chrono::milliseconds(100);
	}

	double LoadingScreen::getTotalElapsedMs() const noexcept
	{
		const auto now = std::chrono::steady_clock::now();
		return std::chrono::duration<double, std::milli>(now - m_startTime).count();
	}

	void LoadingScreen::advanceTiming(const char* stageName)
	{
		const auto now = std::chrono::steady_clock::now();
		const double deltaMs = std::chrono::duration<double, std::milli>(now - m_lastStageTick).count();
		m_lastStageTick = now;

		if (m_activeStageIndex >= 0 && static_cast<size_t>(m_activeStageIndex) < m_stages.size())
		{
			m_stages[m_activeStageIndex].elapsedMs += deltaMs;
		}

		const std::string nextStage = stageName ? stageName : "";
		if (nextStage.empty())
		{
			return;
		}

		if (m_activeStageIndex >= 0 && static_cast<size_t>(m_activeStageIndex) < m_stages.size() &&
			m_stages[m_activeStageIndex].name == nextStage)
		{
			++m_stages[m_activeStageIndex].itemCount;
			return;
		}

		if (m_activeStageIndex >= 0 && static_cast<size_t>(m_activeStageIndex) < m_stages.size())
		{
			m_stages[m_activeStageIndex].active = false;
			m_stages[m_activeStageIndex].completed = true;
		}

		for (size_t i = 0; i < m_stages.size(); ++i)
		{
			if (m_stages[i].name == nextStage)
			{
				m_activeStageIndex = static_cast<int>(i);
				m_stages[i].active = true;
				m_stages[i].completed = false;
				++m_stages[i].itemCount;
				m_currentStage = nextStage;
				return;
			}
		}

		LoadingStageTiming entry{};
		entry.name = nextStage;
		entry.itemCount = 1;
		entry.active = true;
		m_stages.push_back(std::move(entry));
		m_activeStageIndex = static_cast<int>(m_stages.size() - 1);
		m_currentStage = nextStage;
	}

	void LoadingScreen::update(float progress, const char* stageName, const char* detail, bool forcePresent)
	{
		if (!m_active)
		{
			return;
		}

		const bool stageChanged = stageName && (m_currentStage != stageName);
		m_progress = std::clamp(progress, 0.0f, 1.0f);
		advanceTiming(stageName);
		if (detail)
		{
			m_currentDetail = detail;
		}

		if (m_window)
		{
			m_window->pollEvents();
		}

		if (!m_visualEnabled)
		{
			return;
		}

		const auto now = std::chrono::steady_clock::now();
		const double msSincePresent = std::chrono::duration<double, std::milli>(now - m_lastPresentTime).count();
		if (forcePresent || stageChanged || msSincePresent >= 28.0)
		{
			presentFrame();
			m_lastPresentTime = std::chrono::steady_clock::now();
		}
	}

	void LoadingScreen::finish()
	{
		if (!m_active)
		{
			return;
		}

		advanceTiming(m_currentStage.c_str());
		if (m_activeStageIndex >= 0 && static_cast<size_t>(m_activeStageIndex) < m_stages.size())
		{
			m_stages[m_activeStageIndex].active = false;
			m_stages[m_activeStageIndex].completed = true;
		}
		m_progress = 1.0f;
		if (m_visualEnabled)
		{
			m_currentDetail = "Starting frame loop...";
			presentFrame();
		}

		std::string breakdown;
		for (size_t i = 0; i < m_stages.size(); ++i)
		{
			char seg[160];
			std::snprintf(seg, sizeof(seg), "%s=%.1f ms", m_stages[i].name.c_str(), m_stages[i].elapsedMs);
			if (i > 0) breakdown += " | ";
			breakdown += seg;
		}
		df::Log::get().info("Runtime", "Startup loading complete in {:.1f} ms ({})", getTotalElapsedMs(), breakdown);
		m_active = false;
	}

	void LoadingScreen::presentFrame()
	{
		if (!m_visualEnabled || !m_device || !m_swapChain || !m_imguiReady)
		{
			return;
		}

		auto backBuffer = m_swapChain->getBackBufferTexture();
		if (!backBuffer)
		{
			return;
		}

		auto ctx = m_device->getImmediate();
		std::shared_ptr<df::rhi::IGpuTexture> rtvs[] = {backBuffer};
		ctx->setRenderTargets(rtvs, nullptr);
		ctx->clearRenderTarget(backBuffer, df::Color(0.055f, 0.062f, 0.082f, 1.0f));

		ImGui_ImplDX11_NewFrame();
		ImGui_ImplWin32_NewFrame();
		ImGui::NewFrame();

		const ImGuiViewport* vp = ImGui::GetMainViewport();
		const ImVec2 center = vp->GetCenter();
		const float cardWidth = std::min(680.0f, vp->WorkSize.x * 0.88f);

		ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(cardWidth, 0.0f), ImGuiCond_Always);
		ImGui::SetNextWindowViewport(vp->ID);

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f, 20.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.085f, 0.095f, 0.125f, 0.96f));
		ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.24f, 0.30f, 0.42f, 0.75f));

		constexpr ImGuiWindowFlags kCardFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
												ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;

		if (ImGui::Begin("##DarkFireLoadingScreen", nullptr, kCardFlags))
		{
			drawLoadingCard(cardWidth);
		}
		ImGui::End();
		ImGui::PopStyleColor(2);
		ImGui::PopStyleVar(2);

		ImGui::Render();
		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

		ImGuiIO& io = ImGui::GetIO();
		if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
		{
			ImGui::UpdatePlatformWindows();
			ImGui::RenderPlatformWindowsDefault();
		}

		m_swapChain->present(false);
	}

	void LoadingScreen::drawLoadingCard(float cardWidth)
	{
		const double totalMs = std::max(1.0, getTotalElapsedMs());
		ImGui::TextColored(ImVec4(0.95f, 0.68f, 0.25f, 1.0f), "DARKFIRE ENGINE 2.0");
		ImGui::SameLine();
		ImGui::TextDisabled("  |  Loading %s", m_projectName.c_str());

		ImGui::SameLine(std::max(10.0f, cardWidth - 135.0f));
		ImGui::TextDisabled("%.2f s elapsed", totalMs / 1000.0);

		ImGui::Spacing();
		char pctBuf[32];
		std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(m_progress * 100.0f + 0.5f));
		ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.26f, 0.66f, 0.96f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.14f, 0.16f, 0.21f, 1.0f));
		ImGui::ProgressBar(m_progress, ImVec2(-1.0f, 22.0f), pctBuf);
		ImGui::PopStyleColor(2);

		ImGui::Spacing();
		ImGui::Text("%s: %s", m_currentStage.empty() ? "Initializing" : m_currentStage.c_str(),
			m_currentDetail.empty() ? "..." : m_currentDetail.c_str());

		if (!m_stages.empty())
		{
			drawStageBreakdown(totalMs);
		}
	}

	// One row per startup stage: name (highlighted while active, green when done), item count, time, and a bar
	// showing its share of the total; the slowest stage's bar is orange.
	void LoadingScreen::drawStageBreakdown(double totalMs)
	{
		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();
		ImGui::TextDisabled("Stage Timing Breakdown");

		if (ImGui::BeginTable("##LoadBreakdown", 4, ImGuiTableFlags_SizingFixedFit))
		{
			ImGui::TableSetupColumn("Stage", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Items", ImGuiTableColumnFlags_WidthFixed, 54.0f);
			ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 78.0f);
			ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthFixed, 130.0f);

			double maxStageMs = 1.0;
			for (const auto& s : m_stages) maxStageMs = std::max(maxStageMs, s.elapsedMs);

			for (const auto& st : m_stages)
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				if (st.active)
				{
					ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.28f, 1.0f), "> %s", st.name.c_str());
				}
				else if (st.completed)
				{
					ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.55f, 1.0f), "  %s", st.name.c_str());
				}
				else
				{
					ImGui::TextDisabled("  %s", st.name.c_str());
				}

				ImGui::TableNextColumn();
				ImGui::TextDisabled("%u", st.itemCount);

				ImGui::TableNextColumn();
				if (st.elapsedMs >= 1000.0) ImGui::Text("%.2f s", st.elapsedMs / 1000.0);
				else ImGui::Text("%.0f ms", st.elapsedMs);

				ImGui::TableNextColumn();
				const float share = static_cast<float>(std::clamp(st.elapsedMs / totalMs, 0.0, 1.0));
				const ImVec4 barCol = (st.elapsedMs >= maxStageMs * 0.99 && totalMs > 50.0)
										  ? ImVec4(0.95f, 0.62f, 0.22f, 1.0f)
										  : ImVec4(0.32f, 0.62f, 0.88f, 1.0f);
				ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barCol);
				ImGui::ProgressBar(share, ImVec2(124.0f, 12.0f), "");
				ImGui::PopStyleColor();
			}
			ImGui::EndTable();
		}
	}
}
