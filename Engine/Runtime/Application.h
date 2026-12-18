#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Timer.h"
#include "Engine/Platform/Window.h"
#include "Engine/Platform/Input.h"
#include "Engine/Runtime/Config.h"
#include "Engine/Runtime/LayerStack.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/RHI/IRHI.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Physics/IPhysicsWorld.h"
#include "Engine/Core/EngineContext.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <cstdint>

namespace df::runtime
{
	struct FrameLatencySample
	{
		double waitCompleteTimeMs = 0.0;
		double inputSampleTimeMs = 0.0;
		double simStartTimeMs = 0.0;
		double simEndTimeMs = 0.0;
		double renderSubmitTimeMs = 0.0;
		double presentCompleteTimeMs = 0.0;

		[[nodiscard]] double frameTimeMs() const noexcept { return presentCompleteTimeMs - waitCompleteTimeMs; }
		[[nodiscard]] double inputToPresentLatencyMs() const noexcept
		{
			return presentCompleteTimeMs - inputSampleTimeMs;
		}
		[[nodiscard]] double simulationCpuTimeMs() const noexcept { return simEndTimeMs - simStartTimeMs; }
		[[nodiscard]] double renderCpuTimeMs() const noexcept { return presentCompleteTimeMs - simEndTimeMs; }

		[[nodiscard]] double getFrameTimeMs() const noexcept { return frameTimeMs(); }
		[[nodiscard]] double getInputToPresentLatencyMs() const noexcept { return inputToPresentLatencyMs(); }
		[[nodiscard]] double getSimulationCpuTimeMs() const noexcept { return simulationCpuTimeMs(); }
		[[nodiscard]] double getRenderCpuTimeMs() const noexcept { return renderCpuTimeMs(); }
	};

	struct FrameLatencyStats
	{
		float medianFrameTimeMs = 0.0f; // P50
		float p95FrameTimeMs = 0.0f;    // 95th percentile
		float p99FrameTimeMs = 0.0f;    // 99th percentile / worst-case
		float medianInputToPresentMs = 0.0f;
		float p95InputToPresentMs = 0.0f;
		float p99InputToPresentMs = 0.0f;
		uint64_t sampleCount = 0;
	};

	class DF_API LatencyTelemetry
	{
	public:
		static constexpr size_t DEFAULT_CAPACITY = 120;

		explicit LatencyTelemetry(size_t capacity = DEFAULT_CAPACITY);

		void pushSample(const FrameLatencySample& sample);
		[[nodiscard]] FrameLatencyStats getStats() const;
		[[nodiscard]] FrameLatencyStats computeStats() const { return getStats(); }

		[[nodiscard]] size_t getSampleCount() const noexcept { return m_samples.size(); }
		[[nodiscard]] uint64_t getTotalSampleCount() const noexcept { return m_totalSampleCount; }
		[[nodiscard]] const std::vector<FrameLatencySample>& getSamples() const noexcept { return m_samples; }
		void clear() noexcept;

	private:
		size_t m_capacity = DEFAULT_CAPACITY;
		size_t m_head = 0;
		uint64_t m_totalSampleCount = 0;
		std::vector<FrameLatencySample> m_samples;
	};

	class DF_API Application
	{
	public:
		explicit Application(const ProjectConfig& config = ProjectConfig{});
		virtual ~Application();

		Application(const Application&) = delete;
		Application& operator=(const Application&) = delete;

		static Application& get() noexcept { return *s_instance; }
		static Application* getInstance() noexcept { return s_instance; }
		static bool hasInstance() noexcept { return s_instance != nullptr; }

		bool init();
		void run(int maxFrames = -1);
		void close();

		void beginLoadingScreen(const std::string& projectName);
		void updateLoadingProgress(float progress, const char* stage, const char* detail, bool forcePresent = false);
		void finishLoadingScreen();
		[[nodiscard]] const LoadingScreen& getLoadingScreen() const noexcept { return m_loadingScreen; }

		void pushLayer(std::shared_ptr<Layer> layer);
		void pushOverlay(std::shared_ptr<Layer> overlay);

		df::platform::Window* getWindowPtr() noexcept { return m_window.get(); }
		const df::platform::Window* getWindowPtr() const noexcept { return m_window.get(); }
		bool hasWindow() const noexcept { return m_window != nullptr; }
		df::platform::Window& getWindow() noexcept { return *m_window; }
		const df::platform::Window& getWindow() const noexcept { return *m_window; }

		df::rhi::IRHIDevice& getDevice() noexcept { return *m_device; }
		const df::rhi::IRHIDevice& getDevice() const noexcept { return *m_device; }
		[[nodiscard]] df::rhi::LowLatencyCapabilities getLowLatencyCapabilities() const noexcept
		{
			return m_device ? m_device->getLowLatencyCapabilities() : df::rhi::LowLatencyCapabilities{};
		}
		bool setLowLatencyMode(df::rhi::LowLatencyMode mode, uint32_t minimumIntervalUs = 0) noexcept
		{
			return m_device ? m_device->setLowLatencyMode(mode, minimumIntervalUs) : false;
		}
		df::rhi::ISwapChain* getSwapChain() noexcept { return m_swapChain.get(); }
		std::shared_ptr<df::rhi::ISwapChain> getSwapChainShared() const noexcept { return m_swapChain; }
		df::renderer::SceneRenderer& getRenderer() noexcept { return *m_sceneRenderer; }
		df::physics::IPhysicsWorld& getPhysicsWorld() noexcept { return *m_physicsWorld; }
		const ProjectConfig& getConfig() const noexcept { return m_config; }
		void setVSync(bool vsync) noexcept { m_config.vsync = vsync; }
		[[nodiscard]] bool isVSync() const noexcept { return m_config.vsync; }
		float getFrameAlpha() const noexcept { return m_frameAlpha; }
		LayerStack& getLayerStack() noexcept { return m_layerStack; }
		const LayerStack& getLayerStack() const noexcept { return m_layerStack; }
		[[nodiscard]] const LatencyTelemetry& getLatencyTelemetry() const noexcept { return m_latencyTelemetry; }
		[[nodiscard]] FrameLatencyStats getLatencyStats() const noexcept { return m_latencyTelemetry.getStats(); }

		// Queue a capture of the rendered scene. It is taken after all layers have rendered and BEFORE
		// ImGui and Present, so it never contains UI, overlays (e.g. NVIDIA/Steam) or stale flip-model buffers.
		// atFrame <= 0: next frame. atFrame > 0: the frame whose 1-based index within run() equals atFrame.
		using ScreenshotCallback = std::function<void(bool ok, const std::string& path)>;
		void requestScreenshot(const std::string& path, ScreenshotCallback onComplete = {}, int atFrame = 0);

		// Free-form key/value options set by the host (e.g. Player "--launch demo.time=12") for game modules.
		void setLaunchOption(const std::string& key, const std::string& value) { m_launchOptions[key] = value; }
		[[nodiscard]] std::optional<std::string> getLaunchOption(const std::string& key) const
		{
			const auto it = m_launchOptions.find(key);
			return it != m_launchOptions.end() ? std::optional<std::string>(it->second) : std::nullopt;
		}

	protected:
		virtual void onInit() {}
		virtual void onShutdown() {}

	private:
		void onWindowResize(uint32_t width, uint32_t height);
		void setLatencyMarker(df::rhi::LowLatencyMarker marker, int frameCount);
		void waitForFrameAndPollInput(df::Timer& timer, FrameLatencySample& sample);
		void runFixedUpdates(float& accumulator, float fixedDeltaTime);
		void updateAndRenderLayers(float frameTime, int frameCount);

		static Application* s_instance;

		ProjectConfig m_config;
		bool m_running = false;
		float m_frameAlpha = 1.0f;

		std::unique_ptr<df::platform::Window> m_window;
		std::shared_ptr<df::rhi::IRHIDevice> m_device;
		std::shared_ptr<df::rhi::ISwapChain> m_swapChain;
		std::unique_ptr<df::renderer::SceneRenderer> m_sceneRenderer;
		std::unique_ptr<df::physics::IPhysicsWorld> m_physicsWorld;
		LayerStack m_layerStack;
		LatencyTelemetry m_latencyTelemetry;
		LoadingScreen m_loadingScreen;

		struct PendingScreenshot
		{
			std::string path;
			ScreenshotCallback onComplete;
			int atFrame = 0;
		};
		std::vector<PendingScreenshot> m_pendingScreenshots;
		std::unordered_map<std::string, std::string> m_launchOptions;
		void servicePendingScreenshots(int frameIndex);

		bool m_imguiInitialized = false;
		void initImGui();
		void shutdownImGui();
		void beginImGuiFrame();
		void endImGuiFrame();
	};
}
