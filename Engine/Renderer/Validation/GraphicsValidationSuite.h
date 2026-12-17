#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Renderer/RenderScene.h"
#include <cstdint>
#include <string>
#include <vector>

namespace Core::Renderer
{
	class SceneRenderer;
}

namespace Core::Renderer::Validation
{
	struct DF_API ValidationCheckResult
	{
		std::string name;
		bool passed = false;
		std::string measuredValue;
		std::string expectedRange;
		std::string details;
	};

	struct DF_API ValidationTestResult
	{
		uint32_t testId = 0;
		std::string testName;
		bool passed = false;
		std::vector<ValidationCheckResult> checks;
		std::vector<std::string> screenshotPaths;
		std::string summaryMetrics;
	};

	struct DF_API ValidationSuiteReport
	{
		bool allPassed = false;
		std::vector<ValidationTestResult> results;
		std::string reportMarkdownPath;
	};

	class DF_API GraphicsValidationSuite
	{
	public:
		static constexpr uint32_t kDefaultWidth = 1280;
		static constexpr uint32_t kDefaultHeight = 720;

		static std::string getTestDisplayName(uint32_t testId);
		static std::string getDebugViewDisplayName(uint32_t debugView);

		static bool buildTestScene(uint32_t testId, SceneRenderer& renderer, RenderScene& outScene,
			uint32_t width = kDefaultWidth, uint32_t height = kDefaultHeight);

		static ValidationTestResult runSingleTest(uint32_t testId, SceneRenderer& renderer,
			const std::string& outputDir = "artifacts/gfx_validation");

		static ValidationSuiteReport runAll(SceneRenderer& renderer,
			const std::string& outputDir = "artifacts/gfx_validation");

		static bool writeReportMarkdown(const ValidationSuiteReport& report, const std::string& filePath);
	};
}
