#pragma once
#include "PlayerOptions.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Runtime/Config.h"
#include <filesystem>
#include <string>

// With no explicit project path, look next to the executable, then in the working directory.
void findProjectFile(PlayerOptions& opts, const std::filesystem::path& exeDir, const std::string& exeStem);

struct LoadedProject
{
	df::runtime::ProjectConfig config;
	std::filesystem::path projectDir;
	bool loaded = false;
};

// Loads the project from disk, then from Game.pak, then falls back to a packaged or template project.
LoadedProject loadProjectConfig(df::EngineContext& ctx, PlayerOptions& opts, const std::filesystem::path& exeDir,
	const std::string& exeStem);

std::filesystem::path resolveModulePath(const df::runtime::ProjectConfig& config, const std::filesystem::path& exeDir,
	const std::string& exeStem, const std::filesystem::path& projectDir);
