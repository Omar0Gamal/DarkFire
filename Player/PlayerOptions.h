#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// Command-line options for Player.exe.
struct PlayerOptions
{
	std::string projectPath;
	std::string overrideScene;
	std::string screenshotPath;
	int overrideDebugView = -1;
	std::string validateGfxArg;
	std::string validateOutDir = "artifacts/gfx_validation";

	// Reference comparison (requires --screenshot): measure the capture against a reference image.
	std::string compareRefPath;   // --compare-ref <image>
	std::string metricsOutPath;   // --metrics-out <json>, defaults to <screenshot>.metrics.json
	bool gateOnMetrics = false;   // --gate: non-zero exit code if the comparison fails thresholds

	// --launch key=value (repeatable): forwarded to Application::setLaunchOption for game modules.
	// --demo is shorthand for --launch demo.play=1.
	std::vector<std::pair<std::string, std::string>> launchOptions;

	int maxFrames = -1;
	bool isServerMode = false;
	int instanceId = -1;
	std::filesystem::path userDir;
};

PlayerOptions ParsePlayerOptions(int argc, char** argv);

// Runs the --compare-ref check for a finished capture. Returns true when it passed (or no gate requested).
bool RunReferenceComparison(const PlayerOptions& options);
