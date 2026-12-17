#include "Engine/Runtime/EngineContext.h"
#include "Engine/Runtime/Application.h"
#include "Engine/Runtime/Config.h"
#include "Engine/Runtime/GameModuleLoader.h"
#include "Engine/Runtime/SceneRuntimeLayer.h"
#include "Engine/RHI/RHIFactory.h"
#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/Validation/GraphicsValidationSuite.h"
#include "Engine/Core/Assets/AssetManager.h"
#include "Engine/Platform/CrashHandler.h"
#include "PlayerOptions.h"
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

int main(int argc, char** argv)
{
	Platform::CrashHandler::install();

	auto& ctx = Core::EngineContext::get();
	ctx.log.info("Player", "DarkFire Player Runtime booting up (v2.0)...");

	try
	{
		std::filesystem::path exePath = getExecutablePath();
		std::filesystem::path exeDir = exePath.parent_path();
		std::string exeStem = exePath.stem().string();

		// Mount Engine.pak and Game.pak if present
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
		PlayerOptions opts = parsePlayerOptions(argc, argv);

		if (!opts.validateGfxArg.empty())
		{
			ctx.log.info("Player", "Starting Graphics Validation Suite (--validate-gfx {})...", opts.validateGfxArg);
			auto rhiDevice = Core::RHI::createRHIDevice(Core::RHI::BackendType::D3D11, false);
			if (!rhiDevice)
			{
				ctx.log.fatal("Player", "Failed to initialize D3D11 RHI device for headless graphics validation.");
				return 1;
			}

			Core::Renderer::SceneRenderer renderer(*rhiDevice);
			if (opts.validateGfxArg == "all" || opts.validateGfxArg == "ALL")
			{
				auto report =
					Core::Renderer::Validation::GraphicsValidationSuite::runAll(renderer, opts.validateOutDir);
				ctx.log.info("Player", "Graphics Validation Suite complete: {} (report: {})",
					report.allPassed ? "ALL TESTS PASSED" : "FAILURES DETECTED", report.reportMarkdownPath);
				return report.allPassed ? 0 : 1;
			}

			int singleId = std::stoi(opts.validateGfxArg);
			auto res = Core::Renderer::Validation::GraphicsValidationSuite::runSingleTest(
				static_cast<uint32_t>(singleId), renderer, opts.validateOutDir);
			Core::Renderer::Validation::ValidationSuiteReport singleReport{};
			singleReport.allPassed = res.passed;
			singleReport.results.push_back(res);
			Core::Renderer::Validation::GraphicsValidationSuite::writeReportMarkdown(singleReport,
				opts.validateOutDir + "/validation_report.md");

			if (opts.overrideDebugView >= 0)
			{
				Core::Renderer::RenderScene dvScene{};
				if (Core::Renderer::Validation::GraphicsValidationSuite::buildTestScene(static_cast<uint32_t>(singleId),
						renderer, dvScene))
				{
					dvScene.environment.debugView = static_cast<uint32_t>(opts.overrideDebugView);
					Core::Renderer::RenderView rv{};
					rv.width = Core::Renderer::Validation::GraphicsValidationSuite::kDefaultWidth;
					rv.height = Core::Renderer::Validation::GraphicsValidationSuite::kDefaultHeight;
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

		if (!opts.userDir.empty())
		{
			std::error_code ec;
			std::filesystem::create_directories(opts.userDir, ec);
			ctx.log.info("Player", "User directory configured: {} (Instance ID: {})", opts.userDir.string(),
				opts.instanceId);
		}

		// If no explicit project path, look in exeDir
		if (opts.projectPath.empty())
		{
			if (std::filesystem::exists(exeDir / "Project.dfproj"))
			{
				opts.projectPath = (exeDir / "Project.dfproj").string();
			}
			else if (std::filesystem::exists(exeDir / (exeStem + ".dfproj")))
			{
				opts.projectPath = (exeDir / (exeStem + ".dfproj")).string();
			}
			else if (std::filesystem::exists("Project.dfproj"))
			{
				opts.projectPath = "Project.dfproj";
			}
			else
			{
				std::error_code ec;
				for (const auto& entry : std::filesystem::directory_iterator(exeDir, ec))
				{
					if (entry.is_regular_file() && entry.path().extension() == ".dfproj")
					{
						opts.projectPath = entry.path().string();
						break;
					}
				}
			}
		}

		Runtime::ProjectConfig config{};
		bool configLoaded = false;
		std::filesystem::path projectDir = exeDir;

		if (!opts.projectPath.empty() && !std::filesystem::exists(opts.projectPath))
		{
			std::filesystem::path alt = std::filesystem::path(opts.projectPath).parent_path() / "Project.dfproj";
			if (std::filesystem::exists(alt))
			{
				opts.projectPath = alt.string();
			}
		}

		// 1. Try loading from physical disk file
		if (!opts.projectPath.empty() && std::filesystem::exists(opts.projectPath))
		{
			ctx.log.info("Player", "Target Project: {}", opts.projectPath);
			auto configRes = Runtime::ProjectConfig::load(opts.projectPath);
			if (configRes.isOk())
			{
				config = configRes.value();
				configLoaded = true;
				projectDir = std::filesystem::absolute(opts.projectPath).parent_path();
			}
			else
			{
				ctx.log.warn("Player", "Failed to load project config from disk: {}", configRes.error());
			}
		}

		// 2. Try loading from mounted Game.pak VFS
		if (!configLoaded && ctx.vfs.exists("/Project.dfproj"))
		{
			ctx.log.info("Player", "Loading project configuration from Game.pak (/Project.dfproj)...");
			auto fileRes = ctx.vfs.readTextFile("/Project.dfproj");
			if (fileRes.isOk())
			{
				auto configRes = Runtime::ProjectConfig::loadFromString(fileRes.value());
				if (configRes.isOk())
				{
					config = configRes.value();
					configLoaded = true;
				}
				else
				{
					ctx.log.warn("Player", "Failed to parse Project.dfproj from pak: {}", configRes.error());
				}
			}
		}

		// 3. Fallback for standalone packaged game
		if (!configLoaded)
		{
			if (std::filesystem::exists(exeDir / (exeStem + ".dll")) || std::filesystem::exists(exeDir / "Game.pak"))
			{
				ctx.log.info("Player", "Using packaged standalone configuration for '{}'", exeStem);
				config.name = exeStem;
				if (std::filesystem::exists(exeDir / "Scenes/SponzaAtrium.scene"))
				{
					config.startScene = "Scenes/SponzaAtrium.scene";
				}
				else if (std::filesystem::exists(exeDir / "Scenes/Playground.scene"))
				{
					config.startScene = "Scenes/Playground.scene";
				}
				else
				{
					std::error_code ec;
					for (const auto& entry : std::filesystem::directory_iterator(exeDir / "Scenes", ec))
					{
						if (entry.is_regular_file() && entry.path().extension() == ".scene")
						{
							config.startScene = "Scenes/" + entry.path().filename().string();
							break;
						}
					}
					if (config.startScene.empty())
					{
						config.startScene = "Scenes/Playground.scene";
					}
				}
				config.modulePath = (exeDir / (exeStem + ".dll")).string();
				configLoaded = true;
			}
			else if (std::filesystem::exists("Templates/Playground3D/Project.dfproj"))
			{
				auto configRes = Runtime::ProjectConfig::load("Templates/Playground3D/Project.dfproj");
				if (configRes.isOk())
				{
					config = configRes.value();
					configLoaded = true;
					projectDir = "Templates/Playground3D";
				}
			}
		}

		if (!configLoaded)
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
			Core::AssetManager::get().init(projectDir);
		}

		// Resolve config name
		std::string configName = "Debug";
#if defined(DF_ASAN)
		configName = "Debug-ASan";
#elif defined(DF_RELEASE)
		configName = "Release";
#elif defined(DF_DIST)
		configName = "Dist";
#endif

		// Resolve module path
		std::string modPathStr = config.modulePath;
		size_t tokenPos = modPathStr.find("%CONFIG%");
		if (tokenPos != std::string::npos)
		{
			modPathStr.replace(tokenPos, 8, configName);
		}

		std::filesystem::path modulePath = modPathStr;
		if (std::filesystem::exists(exeDir / (config.name + ".dll")))
		{
			modulePath = exeDir / (config.name + ".dll");
		}
		else if (std::filesystem::exists(exeDir / (exeStem + ".dll")))
		{
			modulePath = exeDir / (exeStem + ".dll");
		}
		else if (!std::filesystem::exists(modulePath))
		{
			// Try relative to project directory
			modulePath = projectDir / modPathStr;
		}
		if (!std::filesystem::exists(modulePath))
		{
			// Try root bin directory
			modulePath = "bin/" + configName + "-windows-x86_64/Templates/" + config.name + "/" + config.name + ".dll";
		}

		ctx.log.info("Player", "Loading game module from: {}", modulePath.string());
		auto moduleRes = Runtime::GameModuleLoader::load(modulePath, ctx);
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
		Runtime::Application app(config);
		for (const auto& [key, value] : opts.launchOptions) app.setLaunchOption(key, value);
		if (!app.init())
		{
			ctx.log.fatal("Player", "Application initialization failed!");
			return 1;
		}

		// Create Scene Runtime Layer
		auto sceneLayer = std::make_shared<Runtime::SceneRuntimeLayer>();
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
			auto ppView = sceneLayer->getScene()->view<Core::PostProcessingComponent>();
			for (auto e : ppView)
			{
				ppView.get<Core::PostProcessingComponent>(e).debugView = static_cast<uint32_t>(opts.overrideDebugView);
			}
		}

		if (!opts.screenshotPath.empty() && sceneLayer->getScene())
		{
			auto hudView = sceneLayer->getScene()->view<Core::HUDTelemetryComponent>();
			for (auto e : hudView)
			{
				hudView.get<Core::HUDTelemetryComponent>(e).showOverlay = false;
			}
		}

		app.pushLayer(sceneLayer);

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
			app.run(opts.maxFrames);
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

		if (!opts.userDir.empty())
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

		ctx.log.info("Player", "Player shutting down cleanly.");
		return exitCode;
	}
	catch (const std::exception& e)
	{
		ctx.log.fatal("Player", "Unhandled exception caught: {}", e.what());
		return 1;
	}
	catch (...)
	{
		ctx.log.fatal("Player", "Unknown unhandled exception caught.");
		return 1;
	}
}
