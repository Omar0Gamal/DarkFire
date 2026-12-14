#include "Engine/Runtime/Application.h"
#include "Engine/Core/Log/Log.h"

namespace Runtime
{
	void Application::requestScreenshot(const std::string& path, ScreenshotCallback onComplete, int atFrame)
	{
		m_pendingScreenshots.push_back(PendingScreenshot{ path, std::move(onComplete), atFrame });
	}

	// Called from run() after every layer's onUpdate (scene fully rendered) and before ImGui + Present.
	void Application::servicePendingScreenshots(int frameIndex)
	{
		if (m_pendingScreenshots.empty() || !m_sceneRenderer)
		{
			return;
		}

		std::vector<PendingScreenshot> due;
		for (auto it = m_pendingScreenshots.begin(); it != m_pendingScreenshots.end();)
		{
			if (it->atFrame <= frameIndex)
			{
				due.push_back(std::move(*it));
				it = m_pendingScreenshots.erase(it);
			}
			else
			{
				++it;
			}
		}

		for (auto& shot : due)
		{
			const bool ok = m_sceneRenderer->saveScreenshot(shot.path, m_swapChain.get());
			if (!ok)
			{
				Core::Log::Get().warn("Runtime", "Screenshot capture failed: {}", shot.path);
			}
			if (shot.onComplete)
			{
				shot.onComplete(ok, shot.path);
			}
		}
	}
}
