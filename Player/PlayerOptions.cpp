#include "PlayerOptions.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Renderer/Validation/ImageMetrics.h"
#include <algorithm>
#include <fstream>

PlayerOptions parsePlayerOptions(int argc, char** argv)
{
	PlayerOptions o;
	for (int i = 1; i < argc; ++i)
	{
		const std::string arg = argv[i];
		const bool hasValue = i + 1 < argc;
		if (arg == "--project" && hasValue) o.projectPath = argv[++i];
		else if ((arg == "--frames" || arg == "--max-frames") && hasValue) o.maxFrames = std::stoi(argv[++i]);
		else if (arg == "--scene" && hasValue) o.overrideScene = argv[++i];
		else if (arg == "--screenshot" && hasValue) o.screenshotPath = argv[++i];
		else if (arg == "--debug-view" && hasValue) o.overrideDebugView = std::stoi(argv[++i]);
		else if (arg == "--validate-gfx" && hasValue) o.validateGfxArg = argv[++i];
		else if (arg == "--validate-out" && hasValue) o.validateOutDir = argv[++i];
		else if (arg == "--compare-ref" && hasValue) o.compareRefPath = argv[++i];
		else if (arg == "--metrics-out" && hasValue) o.metricsOutPath = argv[++i];
		else if (arg == "--gate") o.gateOnMetrics = true;
		else if (arg == "--sequence-dir" && hasValue) o.sequenceDir = argv[++i];
		else if (arg == "--sequence-start" && hasValue) o.sequenceStart = std::stoi(argv[++i]);
		else if (arg == "--sequence-count" && hasValue) o.sequenceCount = std::stoi(argv[++i]);
		else if (arg == "--sequence-step" && hasValue) o.sequenceStep = std::stoi(argv[++i]);
		else if (arg == "--profile-out" && hasValue) o.profileOutPath = argv[++i];
		else if (arg == "--profile-skip" && hasValue) o.profileSkipFrames = std::stoi(argv[++i]);
		else if (arg == "--gi-reference" && hasValue) o.giReferenceDir = argv[++i];
		else if (arg == "--gi-reference-stride" && hasValue) o.giReferenceStride = std::stoi(argv[++i]);
		else if (arg == "--demo") o.launchOptions.emplace_back("demo.play", "1");
		else if (arg == "--launch" && hasValue)
		{
			const std::string kv = argv[++i];
			const size_t eq = kv.find('=');
			if (eq != std::string::npos) o.launchOptions.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
			else o.launchOptions.emplace_back(kv, "1");
		}
		else if (arg == "--server" || arg == "--headless") o.isServerMode = true;
		else if (arg == "--instance-id" && hasValue) o.instanceId = std::stoi(argv[++i]);
		else if (arg == "--user-dir" && hasValue) o.userDir = argv[++i];
	}
	if (!o.compareRefPath.empty() && o.metricsOutPath.empty() && !o.screenshotPath.empty())
	{
		o.metricsOutPath = std::filesystem::path(o.screenshotPath).replace_extension(".metrics.json").string();
	}
	if (!o.sequenceDir.empty())
	{
		o.sequenceCount = std::max(o.sequenceCount, 1);
		o.sequenceStep = std::max(o.sequenceStep, 1);
		const int lastFrame = o.sequenceStart + (o.sequenceCount - 1) * o.sequenceStep;
		o.maxFrames = std::max(o.maxFrames, lastFrame);
	}
	return o;
}

bool runReferenceComparison(const PlayerOptions& options)
{
	using namespace df::renderer::validation;
	auto& log = df::EngineContext::get().log;
	if (options.compareRefPath.empty())
	{
		return true;
	}
	if (options.screenshotPath.empty())
	{
		log.error("Player", "--compare-ref requires --screenshot.");
		return !options.gateOnMetrics;
	}

	std::string error;
	const auto comparison = ImageMetrics::compareFiles(options.screenshotPath, options.compareRefPath, &error);
	if (!comparison)
	{
		log.error("Player", "Reference comparison failed: {}", error);
		return !options.gateOnMetrics;
	}

	const auto checks = ImageMetrics::evaluate(*comparison);
	log.info("Player", "\n{}", ImageMetrics::toTextReport(*comparison, checks));

	if (!options.metricsOutPath.empty())
	{
		std::error_code ec;
		const std::filesystem::path out(options.metricsOutPath);
		if (out.has_parent_path()) std::filesystem::create_directories(out.parent_path(), ec);
		std::ofstream(out) << ImageMetrics::toJson(*comparison, checks);
		log.info("Player", "Wrote reference metrics to '{}'", options.metricsOutPath);
	}

	bool passed = true;
	for (const auto& c : checks) passed = passed && c.passed;
	return passed || !options.gateOnMetrics;
}
