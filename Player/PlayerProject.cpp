#include "PlayerProject.h"
#include <system_error>
#include <utility>

// With no explicit project path, look next to the executable, then in the working directory.
void findProjectFile(PlayerOptions& opts, const std::filesystem::path& exeDir, const std::string& exeStem)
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

// Loads the project from disk, then from Game.pak, then falls back to a packaged or template project.
LoadedProject loadProjectConfig(df::EngineContext& ctx, PlayerOptions& opts, const std::filesystem::path& exeDir,
	const std::string& exeStem)
{
	df::runtime::ProjectConfig config{};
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
		auto configRes = df::runtime::ProjectConfig::load(opts.projectPath);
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
			auto configRes = df::runtime::ProjectConfig::loadFromString(fileRes.value());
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
			auto configRes = df::runtime::ProjectConfig::load("Templates/Playground3D/Project.dfproj");
			if (configRes.isOk())
			{
				config = configRes.value();
				configLoaded = true;
				projectDir = "Templates/Playground3D";
			}
		}
	}
	return {std::move(config), std::move(projectDir), configLoaded};
}

std::filesystem::path resolveModulePath(const df::runtime::ProjectConfig& config, const std::filesystem::path& exeDir,
	const std::string& exeStem, const std::filesystem::path& projectDir)
{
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
	return modulePath;
}
