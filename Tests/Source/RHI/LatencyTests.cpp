#include <doctest/doctest.h>
#include "Engine/RHI/IRHI.h"
#include "Engine/RHI/Null/NullRHI.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/Components.h"

TEST_CASE("Milestone 4.1: DXGI Waitable SwapChain & Latency Interface")
{
	df::rhi::NullSwapChain swapChain(1920, 1080);

	// Verify defaults
	CHECK(swapChain.getWidth() == 1920);
	CHECK(swapChain.getHeight() == 1080);
	CHECK(swapChain.getBackBufferTexture() != nullptr);
	CHECK(swapChain.isWaitable() == false); // Null swapchain is not hardware waitable
	CHECK(swapChain.isOccluded() == false);
	CHECK(swapChain.isDeviceRemoved() == false);
	CHECK(swapChain.getMaximumFrameLatency() == 1);

	// Verify valid latency setting
	CHECK(swapChain.setMaximumFrameLatency(1) == true);
	CHECK(swapChain.getMaximumFrameLatency() == 1);
	CHECK(swapChain.setMaximumFrameLatency(3) == true);
	CHECK(swapChain.getMaximumFrameLatency() == 3);

	// Verify latency bounds validation
	CHECK(swapChain.setMaximumFrameLatency(0) == false);  // Rejects 0
	CHECK(swapChain.getMaximumFrameLatency() == 3);       // Preserves prior valid latency
	CHECK(swapChain.setMaximumFrameLatency(32) == false); // Rejects > 16
	CHECK(swapChain.getMaximumFrameLatency() == 3);

	// Reset back to 1
	CHECK(swapChain.setMaximumFrameLatency(1) == true);
	CHECK(swapChain.getMaximumFrameLatency() == 1);

	// Verify wait for next frame
	CHECK(swapChain.waitForNextFrame(50) == true);
}

TEST_CASE("Milestone 4.2: Latency Instrumentation & Telemetry Percentiles")
{
	// 1. Synthetic samples test
	{
		df::runtime::LatencyTelemetry telemetry(120);
		CHECK(telemetry.getSampleCount() == 0);
		CHECK(telemetry.getTotalSampleCount() == 0);

		// Helper metric tests on a single sample
		df::runtime::FrameLatencySample singleSample{};
		singleSample.waitCompleteTimeMs = 100.0;
		singleSample.inputSampleTimeMs = 102.0;
		singleSample.simStartTimeMs = 103.0;
		singleSample.simEndTimeMs = 106.0;
		singleSample.renderSubmitTimeMs = 107.0;
		singleSample.presentCompleteTimeMs = 116.0;

		CHECK(singleSample.frameTimeMs() == doctest::Approx(16.0));
		CHECK(singleSample.inputToPresentLatencyMs() == doctest::Approx(14.0));
		CHECK(singleSample.simulationCpuTimeMs() == doctest::Approx(3.0));
		CHECK(singleSample.renderCpuTimeMs() == doctest::Approx(10.0));
		CHECK(singleSample.getFrameTimeMs() == doctest::Approx(16.0));
		CHECK(singleSample.getInputToPresentLatencyMs() == doctest::Approx(14.0));
		CHECK(singleSample.getSimulationCpuTimeMs() == doctest::Approx(3.0));
		CHECK(singleSample.getRenderCpuTimeMs() == doctest::Approx(10.0));

		// Push 100 monotonically increasing samples: frame times 1..100 ms
		for (int i = 1; i <= 100; ++i)
		{
			df::runtime::FrameLatencySample s{};
			s.waitCompleteTimeMs = 0.0;
			s.inputSampleTimeMs = 1.0;
			s.simStartTimeMs = 2.0;
			s.simEndTimeMs = 3.0;
			s.renderSubmitTimeMs = 3.5;
			s.presentCompleteTimeMs = static_cast<double>(i);
			telemetry.pushSample(s);
		}

		CHECK(telemetry.getSampleCount() == 100);
		CHECK(telemetry.getTotalSampleCount() == 100);

		df::runtime::FrameLatencyStats stats = telemetry.getStats();
		CHECK(stats.sampleCount == 100);

		// For 1..100: rank = 0.5 * 99 = 49.5 => lower=49 (val 50), upper=50 (val 51) => 50.5
		CHECK(stats.medianFrameTimeMs == doctest::Approx(50.5f));
		// rank = 0.95 * 99 = 94.05 => lower=94 (val 95), upper=95 (val 96) => ~95.05
		CHECK(stats.p95FrameTimeMs == doctest::Approx(95.05f));
		// rank = 0.99 * 99 = 98.01 => lower=98 (val 99), upper=99 (val 100) => ~99.01
		CHECK(stats.p99FrameTimeMs == doctest::Approx(99.01f));

		// inputToPresent is i - 1 (0..99 ms)
		// Median: 0.5 * 99 = 49.5
		CHECK(stats.medianInputToPresentMs == doctest::Approx(49.5f));
		CHECK(stats.p95InputToPresentMs == doctest::Approx(94.05f));
		CHECK(stats.p99InputToPresentMs == doctest::Approx(98.01f));

		telemetry.clear();
		CHECK(telemetry.getSampleCount() == 0);
		CHECK(telemetry.getTotalSampleCount() == 0);
	}

	// 2. Headless Application run test
	{
		df::runtime::ProjectConfig config;
		config.name = "TestLatencyApplication";
		config.headless = true;

		df::runtime::Application app(config);
		bool initOk = app.init();
		CHECK(initOk == true);

		// Run 5 bounded frames
		app.run(5);

		const auto& telem = app.getLatencyTelemetry();
		CHECK(telem.getTotalSampleCount() >= 5);
		CHECK(telem.getSampleCount() >= 5);

		df::runtime::FrameLatencyStats stats = app.getLatencyStats();
		CHECK(stats.sampleCount >= 5);
		CHECK(stats.medianFrameTimeMs > 0.0f);
		CHECK(stats.p95FrameTimeMs > 0.0f);
		CHECK(stats.p99FrameTimeMs > 0.0f);
	}
}

TEST_CASE("Milestone 4.3: Low-Latency RHI Capabilities & Frame Markers")
{
	// 1. Null RHI Device capability & marker unit test
	{
		df::rhi::NullRHIDevice device;
		auto caps = device.getLowLatencyCapabilities();
		CHECK(caps.vendor == df::rhi::GpuVendor::Unknown);
		CHECK(caps.vendorId == 0);
		CHECK(caps.waitableSwapChainSupported == true);
		CHECK(caps.reflexSupported == false);
		CHECK(caps.antiLagSupported == false);
		CHECK(caps.activeMode == df::rhi::LowLatencyMode::Off);
		CHECK(device.getLastLowLatencyFrameId() == 0);
		CHECK(device.getMarkerCount() == 0);
		CHECK(device.getSleepCount() == 0);

		// Mode change
		CHECK(device.setLowLatencyMode(df::rhi::LowLatencyMode::On) == true);
		CHECK(device.getLowLatencyCapabilities().activeMode == df::rhi::LowLatencyMode::On);

		CHECK(device.setLowLatencyMode(df::rhi::LowLatencyMode::Ultra, 8000) == true);
		CHECK(device.getLowLatencyCapabilities().activeMode == df::rhi::LowLatencyMode::Ultra);

		// Markers
		device.setLowLatencyMarker(df::rhi::LowLatencyMarker::InputSample, 1);
		device.setLowLatencyMarker(df::rhi::LowLatencyMarker::SimulationStart, 1);
		device.setLowLatencyMarker(df::rhi::LowLatencyMarker::SimulationEnd, 1);
		device.setLowLatencyMarker(df::rhi::LowLatencyMarker::RenderSubmitStart, 1);
		device.setLowLatencyMarker(df::rhi::LowLatencyMarker::RenderSubmitEnd, 1);
		device.setLowLatencyMarker(df::rhi::LowLatencyMarker::PresentStart, 1);
		device.setLowLatencyMarker(df::rhi::LowLatencyMarker::PresentEnd, 1);

		CHECK(device.getLastLowLatencyFrameId() == 1);
		CHECK(device.getMarkerCount() == 7);

		// Sleep
		device.lowLatencySleep();
		CHECK(device.getSleepCount() == 1);
	}

	// 2. Application integration test: verify Application::run(5) emits markers and sets LowLatencyMode::On
	{
		df::runtime::ProjectConfig config;
		config.name = "TestLowLatencyMarkersApp";
		config.headless = true;

		df::runtime::Application app(config);
		CHECK(app.init() == true);

		// Application::init() enables LowLatencyMode::On
		CHECK(app.getDevice().getLowLatencyCapabilities().activeMode == df::rhi::LowLatencyMode::On);

		// Run 5 bounded frames
		app.run(5);

		// Last frame ID should have advanced to at least 5
		CHECK(app.getDevice().getLastLowLatencyFrameId() >= 5);
	}
}
