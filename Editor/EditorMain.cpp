#include "Engine/Runtime/Application.h"
#include "Engine/Platform/CrashHandler.h"
#include "Editor/EditorLayer.h"
#include <iostream>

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

int main(int argc, char** argv)
{
	df::platform::CrashHandler::install();

	// Ensure working directory is set to repository / engine root if launched from bin/
	std::filesystem::path exeDir = std::filesystem::absolute(std::filesystem::path(argv[0])).parent_path();
	if (!std::filesystem::exists("Engine/Shaders"))
	{
		std::filesystem::path candidate = exeDir / "../../..";
		if (std::filesystem::exists(candidate / "Engine/Shaders"))
		{
			std::filesystem::current_path(candidate);
		}
		else if (std::filesystem::exists(exeDir / "Engine/Shaders"))
		{
			std::filesystem::current_path(exeDir);
		}
	}

	df::runtime::ProjectConfig config;
	config.name = "DarkFire Editor";
	config.windowTitle = "DarkFire Engine - Standalone Editor";
	config.windowWidth = 1600;
	config.windowHeight = 900;
	config.enableImGui = true;

	// Check CLI arguments: Editor.exe --project <path> or Editor.exe <scene>
	std::filesystem::path initialProjPath;
	std::filesystem::path initialScenePath;
	for (int i = 1; i < argc; ++i)
	{
		std::string_view arg = argv[i];
		if ((arg == "--project" || arg == "-p") && i + 1 < argc)
		{
			std::filesystem::path projPath = argv[++i];
			initialProjPath = projPath;
			auto projRes = df::runtime::ProjectConfig::load(projPath);
			if (projRes.isOk())
			{
				config = projRes.value();
				config.windowTitle = "DarkFire Engine - " + config.name;
				config.enableImGui = true;
			}
		}
		else if (arg.ends_with(".scene"))
		{
			initialScenePath = arg;
		}
	}

	df::runtime::Application app(config);
	if (!app.init())
	{
		return 1;
	}

	auto editorLayer = std::make_shared<df::editor::EditorLayer>();
	if (!initialProjPath.empty())
	{
		editorLayer->openProject(initialProjPath);
		if (!initialScenePath.empty())
		{
			editorLayer->openScene(initialScenePath);
		}
	}
	else
	{
		editorLayer->setInProjectManager(true);
		editorLayer->discoverProjects();
	}

	app.pushLayer(editorLayer);
	app.run();

	return 0;
}
