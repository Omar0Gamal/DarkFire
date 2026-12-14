#pragma once

#include "Engine/Core/Scripting/ScriptableEntity.h"
#include "Templates/GraphicsTest3D/Source/BenchmarkAllMilestones.h"
#include <array>
#include <string>

namespace GraphicsTest3D
{
	class BenchmarkController : public Core::ScriptableEntity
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
		void updateFlycam(float deltaTime);

	private:
		BenchmarkAllMilestones m_milestones;
		uint32_t m_currentDebugView = 0;
		std::array<float, 180> m_frameTimes{};
		size_t m_frameCount = 0;
		size_t m_frameIndex = 0;
		std::array<float, 180> m_sortedBuffer{};
		float m_uiUpdateTimer = 0.0f;
		std::string m_lastBannerText;
	};
}
