#pragma once

#include "Engine/Scripting/ScriptableEntity.h"
#include "Templates/GraphicsTest3D/Source/BenchmarkAllMilestones.h"
#include "Templates/GraphicsTest3D/Source/DemoCameraPath.h"
#include <array>
#include <optional>
#include <string>

namespace GraphicsTest3D
{
	class BenchmarkController : public df::ScriptableEntity
	{
	public:
		void onCreate() override;
		void onStart() override;
		void onUpdate(float deltaTime) override;

		void snapToScreenshotCamera();
		void setDebugView(uint32_t viewIdx);
		void loadSceneFile(const std::string& scenePath);

		[[nodiscard]] BenchmarkAllMilestones& getMilestones() noexcept { return m_milestones; }
		[[nodiscard]] const BenchmarkAllMilestones& getMilestones() const noexcept { return m_milestones; }

	private:
		void handleRenderToggleKeys();
		void recordFrameTime(float deltaTime);
		void updateTelemetryBanner(float deltaTime);
		void updateFlycam(float deltaTime);
		// Demo fly-through: P toggles playback; any flycam input (right mouse) takes over.
		// Launch options: demo.play=1 autoplays, demo.time=<s> pins the camera at that point of the path.
		void readDemoLaunchOptions();
		void enableDemoAutoExposure(float exposureKey);
		static constexpr float kDemoExposureKey =
			0.7f; // calibrated so the reference pose matches the fixed-exposure still
		void updateDemoCamera(float deltaTime);

	private:
		BenchmarkAllMilestones m_milestones;
		uint32_t m_currentDebugView = 0;
		std::array<float, 180> m_frameTimes{};
		size_t m_frameCount = 0;
		size_t m_frameIndex = 0;
		std::array<float, 180> m_sortedBuffer{};
		float m_uiUpdateTimer = 0.0f;
		std::string m_lastBannerText;

		DemoCameraPath m_demoPath = DemoCameraPath::sponzaTour();
		bool m_demoPlaying = false;
		float m_demoTime = 0.0f;
		std::optional<float> m_demoPinnedTime;
		float m_demoFixedStep = 0.0f; // > 0: deterministic playback step (seconds per frame)
	};
}
