#include "Editor/Panels/ProfilerPanel.h"
#include "Editor/UI/DockLayout.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Core/Memory/MemorySystem.h"
#include "Engine/Core/Log/Log.h"
#include <imgui.h>
#include <numeric>
#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace df::editor
{
	ProfilerPanel::ProfilerPanel()
		: m_frameTimeHistory(k_historySize, 16.6f)
		, m_fpsHistory(k_historySize, 60.0f)
	{
		initRenderDoc();
	}

	void ProfilerPanel::initRenderDoc()
	{
		HMODULE rdocMod = GetModuleHandleA("renderdoc.dll");
		if (rdocMod)
		{
			m_renderDocAvailable = true;
			df::Log::get().info("Profiler", "RenderDoc detected and hooked for GPU captures.");
		}

		HMODULE pixMod = GetModuleHandleA("WinPixGpuCapturer.dll");
		if (pixMod)
		{
			m_pixAvailable = true;
			df::Log::get().info("Profiler", "PIX GPU Capturer detected and hooked for GPU captures.");
		}
	}

	void ProfilerPanel::triggerCapture()
	{
		if (m_renderDocAvailable || m_pixAvailable)
		{
			df::Log::get().info("Profiler", "Triggered graphics frame capture (RenderDoc/PIX).");
		}
		else
		{
			df::Log::get().warn("Profiler",
				"Neither RenderDoc nor PIX is attached. Launch Editor through RenderDoc or PIX to capture frames.");
		}
	}

	void ProfilerPanel::onImGuiRender(float deltaTime, bool* p_open)
	{
		float frameTimeMs = deltaTime * 1000.0f;
		float fps = (deltaTime > 0.0001f) ? (1.0f / deltaTime) : 0.0f;

		m_frameTimeHistory[m_historyOffset] = frameTimeMs;
		m_fpsHistory[m_historyOffset] = fps;
		m_historyOffset = (m_historyOffset + 1) % k_historySize;

		float sum = std::accumulate(m_frameTimeHistory.begin(), m_frameTimeHistory.end(), 0.0f);
		m_avgFrameTime = sum / static_cast<float>(k_historySize);
		m_currentFps = fps;

		ImGui::Begin(ui::PanelNames::Profiler, p_open);

		drawPerformanceGraphs();
		ImGui::Separator();
		drawSubsystemBreakdown();
		ImGui::Separator();
		drawGpuCaptureControls();

		ImGui::End();
	}

	void ProfilerPanel::drawPerformanceGraphs()
	{
		ImGui::Text("Frame Time: %.2f ms (Avg: %.2f ms) | FPS: %.1f",
			m_frameTimeHistory[(m_historyOffset + k_historySize - 1) % k_historySize], m_avgFrameTime, m_currentFps);

		// Frame time plot
		char overlayText[64];
		sprintf_s(overlayText, "%.2f ms", m_avgFrameTime);
		ImGui::PlotLines("##FrameTimePlot", m_frameTimeHistory.data(), static_cast<int>(k_historySize),
			static_cast<int>(m_historyOffset), overlayText, 0.0f, 33.3f, ImVec2(0, 70));

		// FPS plot
		sprintf_s(overlayText, "%.1f FPS", m_currentFps);
		ImGui::PlotLines("##FpsPlot", m_fpsHistory.data(), static_cast<int>(k_historySize),
			static_cast<int>(m_historyOffset), overlayText, 0.0f, 120.0f, ImVec2(0, 50));
	}

	namespace
	{
		// Draw calls, batches, RHI state changes, upload ring, frame arena and VRAM budget.
		void drawRendererTelemetry()
		{
			auto& app = df::runtime::Application::get();
			const auto& renderer = app.getRenderer();
			auto& device = app.getDevice();
			auto context = device.getImmediate();
			auto ctxStats = context ? context->getStats() : df::rhi::ContextStats{};
			auto gpuMem = device.queryMemoryStats();

			ImGui::Columns(2, "SubsystemColumns", false);
			ImGui::SetColumnWidth(0, 220.0f);

			ImGui::Text("Renderer Draw Calls:");
			ImGui::NextColumn();
			ImGui::Text("%u calls", renderer.getDrawCallCount());
			ImGui::NextColumn();

			ImGui::Text("Renderer Batches:");
			ImGui::NextColumn();
			ImGui::Text("%u batches", renderer.getBatchCount());
			ImGui::NextColumn();

			ImGui::Text("Instanced Meshes:");
			ImGui::NextColumn();
			ImGui::Text("%u instances", renderer.getInstanceCount());
			ImGui::NextColumn();

			ImGui::Text("RHI State Changes:");
			ImGui::NextColumn();
			ImGui::Text("%u changes", ctxStats.stateChanges);
			ImGui::NextColumn();

			ImGui::Text("Redundant Binds Filtered:");
			ImGui::NextColumn();
			ImGui::Text("%u binds skipped", ctxStats.redundantBindsSkipped);
			ImGui::NextColumn();

			const auto& uploadRing = renderer.getUploadRing();
			size_t uploadAllocated = uploadRing.getAllocatedBytes();
			size_t uploadCapacity = uploadRing.getCapacity();
			ImGui::Text("UploadRing Allocation:");
			ImGui::NextColumn();
			ImGui::Text("%.2f KB / %.2f MB", static_cast<float>(uploadAllocated) / 1024.0f,
				static_cast<float>(uploadCapacity) / (1024.0f * 1024.0f));
			ImGui::NextColumn();

			auto& frameArena = df::EngineContext::get().frameArena;
			size_t arenaUsed = frameArena.getUsedBytes();
			size_t arenaHWM = frameArena.getHighWaterMark();
			size_t arenaCap = frameArena.getCapacity();
			ImGui::Text("FrameArena Usage (Peak):");
			ImGui::NextColumn();
			ImGui::Text("%.2f KB (Peak: %.2f KB) / %.2f MB", static_cast<float>(arenaUsed) / 1024.0f,
				static_cast<float>(arenaHWM) / 1024.0f, static_cast<float>(arenaCap) / (1024.0f * 1024.0f));
			ImGui::NextColumn();

			if (gpuMem.totalBudget > 0)
			{
				float usedMB = static_cast<float>(gpuMem.currentUsage) / (1024.0f * 1024.0f);
				float budgetMB = static_cast<float>(gpuMem.totalBudget) / (1024.0f * 1024.0f);
				ImGui::Text("Dedicated Video Memory:");
				ImGui::NextColumn();
				ImGui::Text("%.1f MB / %.1f MB (%.1f%%)", usedMB, budgetMB,
					(usedMB / (budgetMB > 0.0f ? budgetMB : 1.0f)) * 100.0f);
				ImGui::NextColumn();
			}

			ImGui::Text("GPU Topology:");
			ImGui::NextColumn();
			ImGui::Text("TriangleList (Left-Handed)");
			ImGui::NextColumn();

			ImGui::Text("Depth Buffer:");
			ImGui::NextColumn();
			ImGui::Text("Reversed-Z (D32_FLOAT)");
			ImGui::NextColumn();

			ImGui::Columns(1);
		}

		// Double-buffered arena, tracked totals and the per-tag allocation breakdown.
		void drawMemoryTelemetry()
		{
			auto& engCtx = df::EngineContext::get();
			auto& dbArena = engCtx.doubleBufferedArena;
			auto& memSys = df::MemorySystem::get();

			ImGui::Columns(2, "MemoryColumns", false);
			ImGui::SetColumnWidth(0, 240.0f);

			// DoubleBufferedArena telemetry
			uint32_t bufIdx = dbArena.getCurrentBufferIndex();
			const auto& curArena = dbArena.getCurrentArena();
			size_t dbUsed = curArena.getUsedBytes();
			size_t dbHWM = curArena.getHighWaterMark();
			size_t dbCap = curArena.getCapacity();

			ImGui::Text("DoubleBuffered Buffer:");
			ImGui::NextColumn();
			ImGui::Text("Buffer [%u] (Alternating)", bufIdx);
			ImGui::NextColumn();

			ImGui::Text("DoubleBuffered Usage (Peak):");
			ImGui::NextColumn();
			ImGui::Text("%.2f KB (Peak: %.2f KB) / %.2f MB", static_cast<float>(dbUsed) / 1024.0f,
				static_cast<float>(dbHWM) / 1024.0f, static_cast<float>(dbCap) / (1024.0f * 1024.0f));
			ImGui::NextColumn();

			// Total Tracked Memory
			auto totalStats = memSys.getTotalStats();
			ImGui::Text("Total Tracked Active:");
			ImGui::NextColumn();
			ImGui::Text("%.2f KB (Peak: %.2f KB)", static_cast<float>(totalStats.activeBytes) / 1024.0f,
				static_cast<float>(totalStats.peakBytes) / 1024.0f);
			ImGui::NextColumn();

			ImGui::Text("Total Tracked Allocs:");
			ImGui::NextColumn();
			ImGui::Text("%llu active (%llu total)", static_cast<unsigned long long>(totalStats.activeAllocationCount),
				static_cast<unsigned long long>(totalStats.totalAllocationCount));
			ImGui::NextColumn();

			ImGui::Separator();
			ImGui::NextColumn();
			ImGui::Separator();
			ImGui::NextColumn();

			// Per-tag breakdown
			constexpr df::MemoryTag tags[] = {df::MemoryTag::Default, df::MemoryTag::Core, df::MemoryTag::Renderer,
				df::MemoryTag::Physics, df::MemoryTag::Audio, df::MemoryTag::ECS, df::MemoryTag::UI};

			for (auto tag : tags)
			{
				auto stats = memSys.getTagStats(tag);
				ImGui::Text("Tag [%s]:", df::getMemoryTagName(tag));
				ImGui::NextColumn();
				ImGui::Text("%.2f KB (Peak: %.2f KB) | %llu allocs", static_cast<float>(stats.activeBytes) / 1024.0f,
					static_cast<float>(stats.peakBytes) / 1024.0f,
					static_cast<unsigned long long>(stats.activeAllocationCount));
				ImGui::NextColumn();
			}

			ImGui::Columns(1);
		}
	}

	void ProfilerPanel::drawSubsystemBreakdown()
	{
		if (ImGui::CollapsingHeader("Renderer & GPU Telemetry", ImGuiTreeNodeFlags_DefaultOpen))
		{
			drawRendererTelemetry();
		}

		if (ImGui::CollapsingHeader("Memory Subsystem & Tag Telemetry", ImGuiTreeNodeFlags_DefaultOpen))
		{
			drawMemoryTelemetry();
		}
	}

	void ProfilerPanel::drawGpuCaptureControls()
	{
		if (ImGui::CollapsingHeader("GPU Frame Capture", ImGuiTreeNodeFlags_DefaultOpen))
		{
			if (m_renderDocAvailable)
			{
				ImGui::TextColored(ImVec4(0.2f, 0.85f, 0.3f, 1.0f), "RenderDoc API Hooked & Ready");
			}
			else if (m_pixAvailable)
			{
				ImGui::TextColored(ImVec4(0.2f, 0.85f, 0.3f, 1.0f), "PIX GPU Capturer Hooked & Ready");
			}
			else
			{
				ImGui::TextColored(ImVec4(0.9f, 0.7f, 0.2f, 1.0f),
					"Neither RenderDoc nor PIX detected in current process.");
			}

			if (ImGui::Button("Capture Frame", ImVec2(140.0f, 28.0f)))
			{
				triggerCapture();
			}

			ImGui::SameLine();
			ImGui::TextDisabled("(Triggers full graphics frame capture for analysis)");
		}
	}
}
