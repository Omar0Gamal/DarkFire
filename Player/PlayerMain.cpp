#include "Engine/Core/EngineContext.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Runtime/Config.h"
#include "Engine/Runtime/GameModuleLoader.h"
#include "Engine/Runtime/SceneRuntimeLayer.h"
#include "Engine/RHI/RHIFactory.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include "Engine/Core/Assets/AssetManager.h"
#include "Engine/Platform/CrashHandler.h"
#include "PlayerCapture.h"
#include "PlayerOptions.h"
#include "PlayerProject.h"
#include <iostream>
#include <fstream>
#include <string>
#include <filesystem>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Request high-performance discrete GPU on hybrid / Optimus laptops
extern "C"
{
	__declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
	__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

static std::filesystem::path getExecutablePath()
{
#ifdef _WIN32
	wchar_t path[MAX_PATH];
	DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
	if (len > 0)
	{
		return std::filesystem::path(path);
	}
#endif
	return std::filesystem::current_path() / "Player.exe";
}

static void mountPackages(df::EngineContext& ctx, const std::filesystem::path& exeDir)
{
	if (std::filesystem::exists(exeDir / "Engine.pak"))
	{
		ctx.vfs.mountPak("/engine", exeDir / "Engine.pak");
		ctx.log.info("Player", "Mounted Engine.pak from exe directory: {}", (exeDir / "Engine.pak").string());
	}
	else if (std::filesystem::exists("Engine.pak"))
	{
		ctx.vfs.mountPak("/engine", "Engine.pak");
		ctx.log.info("Player", "Mounted Engine.pak from current directory.");
	}

	if (std::filesystem::exists(exeDir / "Game.pak"))
	{
		ctx.vfs.mountPak("", exeDir / "Game.pak");
		ctx.log.info("Player", "Mounted Game.pak from exe directory: {}", (exeDir / "Game.pak").string());
	}
	else if (std::filesystem::exists("Game.pak"))
	{
		ctx.vfs.mountPak("", "Game.pak");
		ctx.log.info("Player", "Mounted Game.pak from current directory.");
	}
}

static int runGraphicsValidation(df::EngineContext& ctx, const PlayerOptions& opts)
{
	ctx.log.info("Player", "Starting Graphics Validation Suite (--validate-gfx {})...", opts.validateGfxArg);
	auto rhiDevice = df::rhi::createRHIDevice(df::rhi::BackendType::D3D11, false);
	if (!rhiDevice)
	{
		ctx.log.fatal("Player", "Failed to initialize D3D11 RHI device for headless graphics validation.");
		return 1;
	}

	df::renderer::SceneRenderer renderer(*rhiDevice);
	if (opts.validateGfxArg == "all" || opts.validateGfxArg == "ALL")
	{
		auto report = df::renderer::validation::GraphicsValidationSuite::runAll(renderer, opts.validateOutDir);
		ctx.log.info("Player", "Graphics Validation Suite complete: {} (report: {})",
			report.allPassed ? "ALL TESTS PASSED" : "FAILURES DETECTED", report.reportMarkdownPath);
		return report.allPassed ? 0 : 1;
	}

	int singleId = std::stoi(opts.validateGfxArg);
	auto res = df::renderer::validation::GraphicsValidationSuite::runSingleTest(static_cast<uint32_t>(singleId),
		renderer, opts.validateOutDir);
	df::renderer::validation::ValidationSuiteReport singleReport{};
	singleReport.allPassed = res.passed;
	singleReport.results.push_back(res);
	df::renderer::validation::GraphicsValidationSuite::writeReportMarkdown(singleReport,
		opts.validateOutDir + "/validation_report.md");

	if (opts.overrideDebugView >= 0)
	{
		df::renderer::RenderScene dvScene{};
		if (df::renderer::validation::GraphicsValidationSuite::buildTestScene(static_cast<uint32_t>(singleId), renderer,
				dvScene))
		{
			dvScene.environment.debugView = static_cast<uint32_t>(opts.overrideDebugView);
			df::renderer::RenderView rv{};
			rv.width = df::renderer::validation::GraphicsValidationSuite::kDefaultWidth;
			rv.height = df::renderer::validation::GraphicsValidationSuite::kDefaultHeight;
			uint32_t warmups = (singleId == 4 || singleId == 5) ? 120u : 4u;
			if (singleId == 4 || singleId == 5) renderer.resetDDGIHistory();
			for (uint32_t f = 0; f < warmups; ++f) renderer.render(dvScene, rv);
			renderer.saveScreenshot(opts.validateOutDir + "/cli_test" + std::to_string(singleId) + "_view" +
										std::to_string(opts.overrideDebugView) + ".png",
				nullptr);
		}
	}

	return res.passed ? 0 : 1;
}

static void mountContent(df::EngineContext& ctx, const std::filesystem::path& exeDir,
	const std::filesystem::path& projectDir, const df::runtime::ProjectConfig& config)
{
	// Fallback unpacked VFS mounts
	if (std::filesystem::exists("Engine/Content"))
	{
		ctx.vfs.mount("/engine/Content", "Engine/Content");
		ctx.vfs.mount("/engine", "Engine/Content");
	}
	else if (std::filesystem::exists("Engine"))
	{
		ctx.vfs.mount("/engine", "Engine");
	}
	if (!projectDir.empty())
	{
		ctx.vfs.mount("", projectDir);
	}

	// Initialize AssetManager for loose development projects (skip in packaged distributions)
	bool isPackaged = std::filesystem::exists(exeDir / "Game.pak") || std::filesystem::exists("Game.pak");
	if (!isPackaged && !projectDir.empty() && std::filesystem::exists(projectDir / config.assetDirectory))
	{
		df::AssetManager::get().init(projectDir);
	}
}

static void loadStartScene(df::EngineContext& ctx, const std::shared_ptr<df::runtime::SceneRuntimeLayer>& sceneLayer,
	const PlayerOptions& opts, const df::runtime::ProjectConfig& config, const std::filesystem::path& projectDir)
{
	std::string startSceneToLoad = opts.overrideScene.empty() ? config.startScene : opts.overrideScene;
	std::filesystem::path scenePath = projectDir / startSceneToLoad;
	std::string vscenePath = "/" + startSceneToLoad;
	if (std::filesystem::exists(scenePath) || ctx.vfs.exists(vscenePath) ||
		ctx.vfs.exists("/Scenes/" + scenePath.filename().string()))
	{
		ctx.log.info("Player", "Loading start scene: {}", startSceneToLoad);
		sceneLayer->loadScene(scenePath);
	}
	else
	{
		ctx.log.warn("Player", "Start scene '{}' not found. Running with empty scene.", scenePath.string());
	}

	if (opts.overrideDebugView >= 0 && sceneLayer->getScene())
	{
		auto ppView = sceneLayer->getScene()->view<df::PostProcessingComponent>();
		for (auto e : ppView)
		{
			ppView.get<df::PostProcessingComponent>(e).debugView = static_cast<uint32_t>(opts.overrideDebugView);
		}
	}

	if (!opts.screenshotPath.empty() && sceneLayer->getScene())
	{
		auto hudView = sceneLayer->getScene()->view<df::HUDTelemetryComponent>();
		for (auto e : hudView)
		{
			hudView.get<df::HUDTelemetryComponent>(e).showOverlay = false;
		}
	}
}

static int runFrames(df::EngineContext& ctx, df::runtime::Application& app, const PlayerOptions& opts)
{
	int exitCode = 0;
	if (opts.maxFrames > 0)
	{
		ctx.log.info("Player", "Running in bounded frame test mode (maxFrames = {})...", opts.maxFrames);
		bool screenshotOk = true;
		if (!opts.screenshotPath.empty())
		{
			// Captured inside the final frame before Present (see Application::requestScreenshot)
			screenshotOk = false;
			app.requestScreenshot(
				opts.screenshotPath, [&screenshotOk](bool ok, const std::string&) { screenshotOk = ok; },
				opts.maxFrames);
		}
		PlayerCaptureState captures;
		beginPlayerCaptures(app, opts, captures);
		app.run(opts.maxFrames);
		if (!finishPlayerCaptures(app, opts, captures)) exitCode = 1;
		if (!screenshotOk)
		{
			ctx.log.error("Player", "Failed to capture screenshot '{}'.", opts.screenshotPath);
			exitCode = 1;
		}
		else if (!runReferenceComparison(opts))
		{
			exitCode = 2; // --gate: reference comparison outside thresholds
		}
		ctx.log.info("Player", "Bounded frame execution completed.");
	}
	else
	{
		app.run();
	}
	return exitCode;
}

static void writeInstanceLog(df::EngineContext& ctx, const PlayerOptions& opts)
{
	std::ofstream instLog(opts.userDir / "Player.log");
	if (instLog.is_open())
	{
		instLog << "DarkFire Player Instance " << opts.instanceId << " Log\n";
		for (const auto& msg : ctx.log.getRecentMessages(1000))
		{
			instLog << "[" << msg.timestamp << "] [" << msg.category << "] " << msg.text << "\n";
		}
	}
}

int main(int argc, char** argv)
{
	df::platform::CrashHandler::install();

	auto& ctx = df::EngineContext::get();
	ctx.log.info("Player", "DarkFire Player Runtime booting up (v2.0)...");

	try
	{
		std::filesystem::path exePath = getExecutablePath();
		std::filesystem::path exeDir = exePath.parent_path();
		std::string exeStem = exePath.stem().string();

		mountPackages(ctx, exeDir);

		PlayerOptions opts = parsePlayerOptions(argc, argv);

		if (!opts.validateGfxArg.empty()) return runGraphicsValidation(ctx, opts);

		if (!opts.userDir.empty())
		{
			std::error_code ec;
			std::filesystem::create_directories(opts.userDir, ec);
			ctx.log.info("Player", "User directory configured: {} (Instance ID: {})", opts.userDir.string(),
				opts.instanceId);
		}

		if (opts.projectPath.empty()) findProjectFile(opts, exeDir, exeStem);

		LoadedProject project = loadProjectConfig(ctx, opts, exeDir, exeStem);
		df::runtime::ProjectConfig& config = project.config;
		const std::filesystem::path& projectDir = project.projectDir;
		if (!project.loaded)
		{
			ctx.log.error("Player", "No project file or pak configuration found.");
			return 1;
		}

		if (opts.isServerMode)
		{
			config.headless = true;
			config.showLoadingScreen = false;
			ctx.log.info("Player", "Running in Headless Dedicated Server mode (0 GPU allocations, <50 MB RAM)...");
		}

		mountContent(ctx, exeDir, projectDir, config);

		const std::filesystem::path modulePath = resolveModulePath(config, exeDir, exeStem, projectDir);

		ctx.log.info("Player", "Loading game module from: {}", modulePath.string());
		auto moduleRes = df::runtime::GameModuleLoader::load(modulePath, ctx);
		if (moduleRes.isErr())
		{
			ctx.log.error("Player", "Failed to load game module: {}", moduleRes.error());
			return 1;
		}

		auto gameModule = std::move(moduleRes.value());
		ctx.log.info("Player", "Loaded Module: '{}' (v{})", gameModule.getInfo().name, gameModule.getInfo().version);

		// Create and initialize Application
		if (!opts.screenshotPath.empty())
		{
			config.enableImGui = false;
			config.showLoadingScreen = false;
		}
		df::runtime::Application app(config);
		for (const auto& [key, value] : opts.launchOptions) app.setLaunchOption(key, value);
		if (!app.init())
		{
			ctx.log.fatal("Player", "Application initialization failed!");
			return 1;
		}

		// Create Scene Runtime Layer
		auto sceneLayer = std::make_shared<df::runtime::SceneRuntimeLayer>();
		loadStartScene(ctx, sceneLayer, opts, config, projectDir);

		app.pushLayer(sceneLayer);

		const int exitCode = runFrames(ctx, app, opts);
		if (!opts.userDir.empty()) writeInstanceLog(ctx, opts);

		ctx.log.info("Player", "Player shutting down cleanly.");
		return exitCode;
	}
	catch (const std::exception& e)
	{
		ctx.log.fatal("Player", "Unhandled exception caught: {}", e.what());
		return 1;
	}
}
