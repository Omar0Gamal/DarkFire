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
	std::string compareRefPath; // --compare-ref <image>
	std::string metricsOutPath; // --metrics-out <json>, defaults to <screenshot>.metrics.json
	bool gateOnMetrics = false; // --gate: non-zero exit code if the comparison fails thresholds

	// --launch key=value (repeatable): forwarded to Application::setLaunchOption for game modules.
	// --demo is shorthand for --launch demo.play=1.
	std::vector<std::pair<std::string, std::string>> launchOptions;

	// --sequence-dir <dir>: capture frames start, start+step, ... (count of them) as frame_NNNNN.png for the
	// temporal stability / drift metrics in Scripts/temporal_metrics.py.
	std::string sequenceDir;
	int sequenceStart = 240; // --sequence-start
	int sequenceCount = 16;  // --sequence-count
	int sequenceStep = 1;    // --sequence-step

	// --profile-out <json>: per-pass GPU milliseconds averaged after --profile-skip frames (default 120).
	std::string profileOutPath;
	int profileSkipFrames = 120;
	// --gi-reference <dir>: path-trace an irradiance reference every frame (one path per point) and write
	// reference.pfm / ddgi.pfm to <dir> at exit; --gi-reference-stride sets pixels per point (default 4).
	std::string giReferenceDir;
	int giReferenceStride = 4;

	int maxFrames = -1;
	bool isServerMode = false;
	int instanceId = -1;
	std::filesystem::path userDir;
};

PlayerOptions parsePlayerOptions(int argc, char** argv);

// Runs the --compare-ref check for a finished capture. Returns true when it passed (or no gate requested).
bool runReferenceComparison(const PlayerOptions& options);
