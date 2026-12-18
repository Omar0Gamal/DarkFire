#include "CookCommon.h"
#include "CookMeshes.h"
#include "CookPak.h"

#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <filesystem>
#include <algorithm>
#include <cstdint>
#include <chrono>
#include <iomanip>

namespace
{
	std::string toLowerAscii(std::string s)
	{
		std::transform(s.begin(), s.end(), s.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return s;
	}

	bool syncFileByHash(const std::filesystem::path& src, const std::filesystem::path& dst, df::cook::CookCache* cache,
		const std::string& label)
	{
		std::error_code ec;
		if (!std::filesystem::exists(src, ec)) return false;
		const uint64_t srcHash = df::cook::CookCache::computeRawFileHash(src, cache);
		if (std::filesystem::exists(dst, ec) && df::cook::CookCache::computeRawFileHash(dst, nullptr) == srcHash)
		{
			return true;
		}
		std::filesystem::create_directories(dst.parent_path(), ec);
		std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
		if (!ec)
		{
			if (cache) cache->invalidatePathMemo(dst);
			std::cout << "[dfcook] Staged " << label << std::endl;
			return true;
		}
		return false;
	}

	void syncDirectoryByHash(const std::filesystem::path& srcDir, const std::filesystem::path& dstDir,
		df::cook::CookCache* cache, const std::string& prefix)
	{
		std::error_code ec;
		if (!std::filesystem::exists(srcDir, ec)) return;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(srcDir, ec))
		{
			if (!entry.is_regular_file()) continue;
			const auto rel = std::filesystem::relative(entry.path(), srcDir, ec);
			if (!ec) syncFileByHash(entry.path(), dstDir / rel, cache, prefix + "/" + rel.generic_string());
		}
	}

	void stageRuntimeFiles(const std::filesystem::path& projectPath, const std::string& projectName,
		const std::string& configName, const std::filesystem::path& packageDir, df::cook::CookCache* cache)
	{
		std::error_code ec;
		std::filesystem::create_directories(packageDir, ec);

		auto findFirstExisting = [&](const std::vector<std::filesystem::path>& candidates) -> std::filesystem::path
		{
			for (const auto& c : candidates)
				if (std::filesystem::exists(c, ec)) return c;
			return {};
		};

		const std::filesystem::path playerExe = findFirstExisting(
			{std::filesystem::path("bin") / (configName + "-windows-x86_64") / "Player" / "Player.exe",
				"bin/Release-windows-x86_64/Player/Player.exe", "bin/Dist-windows-x86_64/Player/Player.exe",
				"bin/Debug-windows-x86_64/Player/Player.exe"});
		if (!playerExe.empty())
			syncFileByHash(playerExe, packageDir / (projectName + ".exe"), cache, projectName + ".exe");

		const std::filesystem::path moduleDll =
			findFirstExisting({std::filesystem::path("bin") / (configName + "-windows-x86_64") / "Templates" /
								   projectName / (projectName + ".dll"),
				std::filesystem::path("bin") / (configName + "-windows-x86_64") / projectName / (projectName + ".dll"),
				std::filesystem::path("bin/Debug-windows-x86_64/Templates") / projectName / (projectName + ".dll")});
		if (!moduleDll.empty())
			syncFileByHash(moduleDll, packageDir / (projectName + ".dll"), cache, projectName + ".dll");

		const std::filesystem::path engineDll = findFirstExisting(
			{std::filesystem::path("bin") / (configName + "-windows-x86_64") / "DarkFire" / "DarkFire.dll",
				"bin/Dist-windows-x86_64/DarkFire/DarkFire.dll", "bin/Debug-windows-x86_64/DarkFire/DarkFire.dll"});
		if (!engineDll.empty()) syncFileByHash(engineDll, packageDir / "DarkFire.dll", cache, "DarkFire.dll");

		if (std::filesystem::exists(projectPath, ec))
		{
			syncFileByHash(projectPath, packageDir / "Project.dfproj", cache, "Project.dfproj");
			syncFileByHash(projectPath, packageDir / (projectName + ".dfproj"), cache, projectName + ".dfproj");
		}

		const std::filesystem::path projectDir = projectPath.parent_path();
		syncDirectoryByHash(projectDir / "Scenes", packageDir / "Scenes", cache, "Scenes");
		syncDirectoryByHash("Docs/Licenses", packageDir / "Docs" / "Licenses", cache, "Docs/Licenses");

		const std::filesystem::path verPath = packageDir / "version.txt";
		const std::string verStr = "2.0.0\n";
		bool writeVer = true;
		if (std::filesystem::exists(verPath, ec))
		{
			auto existing = df::cook::readDiskFile(verPath);
			if (existing.size() == verStr.size() && std::memcmp(existing.data(), verStr.data(), verStr.size()) == 0)
				writeVer = false;
		}
		if (writeVer)
		{
			std::ofstream vf(verPath, std::ios::binary | std::ios::trunc);
			if (vf.is_open()) vf.write(verStr.data(), static_cast<std::streamsize>(verStr.size()));
		}

		// Prune stale loose intermediate folders and debug artifacts from distribution directory
		std::filesystem::remove_all(packageDir / "Shaders", ec);
		std::filesystem::remove_all(packageDir / "Content", ec);
		std::filesystem::remove_all(packageDir / "Assets", ec);
		std::filesystem::remove_all(packageDir / "Cache", ec);
		std::filesystem::remove(packageDir / "d3dcompiler_47.dll", ec);
		for (const auto& entry : std::filesystem::directory_iterator(packageDir, ec))
		{
			if (entry.is_regular_file() && toLowerAscii(entry.path().extension().string()) == ".pdb")
			{
				std::filesystem::remove(entry.path(), ec);
			}
		}
	}

	struct CookOptions
	{
		std::filesystem::path projectPath = "Templates/Playground3D/Project.dfproj";
		std::filesystem::path outputDir;
		bool hasExplicitOutput = false;
		bool cookShaders = false;
		bool cookTextures = false;
		bool cookMeshes = false;
		bool cookPaks = false;
		bool cookLighting = false;
		bool useCache = true;
		bool forceRecook = false;
		bool keepRawAssets = false;
		bool stageRuntime = false;
		std::string stageConfig = "Release";
		df::cook::BakeQuality bakeQuality = df::cook::BakeQuality::Production;
	};

	// Command line: [project] [output] plus --project, --output/--pak-dir, --shaders, --textures, --meshes, --pak,
	// --lighting, --bake-quality, --cache/--force/--no-cache, --keep-raw, --stage [config], --all. With no stage
	// selected everything is cooked; shaders and paks imply lighting.
	CookOptions parseCookOptions(int argc, char** argv)
	{
		CookOptions opts;
		for (int i = 1; i < argc; ++i)
		{
			std::string arg = argv[i];
			if (arg == "--project" && i + 1 < argc) opts.projectPath = argv[++i];
			else if ((arg == "--output" || arg == "--pak-dir") && i + 1 < argc)
			{
				opts.outputDir = argv[++i];
				opts.hasExplicitOutput = true;
			}
			else if (arg == "--shaders") opts.cookShaders = true;
			else if (arg == "--textures") opts.cookTextures = true;
			else if (arg == "--meshes") opts.cookMeshes = true;
			else if (arg == "--pak" || arg == "--paks") opts.cookPaks = true;
			else if (arg == "--ibl" || arg == "--lighting") opts.cookLighting = true;
			else if ((arg == "--bake-quality" || arg == "-bq") && i + 1 < argc)
			{
				std::string qStr = toLowerAscii(argv[++i]);
				if (qStr == "fast" || qStr == "0") opts.bakeQuality = df::cook::BakeQuality::Fast;
				else if (qStr == "balanced" || qStr == "1") opts.bakeQuality = df::cook::BakeQuality::Balanced;
				else opts.bakeQuality = df::cook::BakeQuality::Production;
			}
			else if (arg == "--cache") opts.useCache = true;
			else if (arg == "--force")
			{
				opts.useCache = true;
				opts.forceRecook = true;
			}
			else if (arg == "--no-cache") opts.useCache = false;
			else if (arg == "--keep-raw") opts.keepRawAssets = true;
			else if (arg == "--stage")
			{
				opts.stageRuntime = true;
				if (i + 1 < argc && argv[i + 1][0] != '-') opts.stageConfig = argv[++i];
			}
			else if (arg == "--all")
			{
				opts.cookShaders = opts.cookTextures = opts.cookMeshes = opts.cookPaks = opts.cookLighting = true;
			}
			else if (!arg.starts_with("--") && i == 1) opts.projectPath = arg;
			else if (!arg.starts_with("--") && i == 2)
			{
				opts.outputDir = arg;
				opts.hasExplicitOutput = true;
			}
		}

		if (!opts.cookShaders && !opts.cookTextures && !opts.cookPaks && !opts.cookLighting && !opts.cookMeshes)
		{
			opts.cookShaders = opts.cookTextures = opts.cookMeshes = opts.cookPaks = opts.cookLighting = true;
		}
		if (opts.cookShaders || opts.cookPaks) opts.cookLighting = true;
		return opts;
	}

	// Convolves every .hdr in the project's Assets/Textures into a specular probe and irradiance map, skipping
	// probes whose cached outputs match the source hash, bake quality and cooker version.
	void cookProjectProbes(const std::filesystem::path& projectPath, const std::filesystem::path& projectCookedDir,
		df::cook::BakeQuality bakeQuality, df::cook::CookCache* projCachePtr)
	{
		std::filesystem::path projectTexDir = projectPath.parent_path() / "Assets" / "Textures";
		std::filesystem::path cookedTexOutDir = projectCookedDir / "Assets" / "Textures";
		std::vector<std::filesystem::path> hdrFiles;
		std::error_code ec;
		if (std::filesystem::exists(projectTexDir, ec))
		{
			for (const auto& entry : std::filesystem::directory_iterator(projectTexDir, ec))
			{
				if (entry.is_regular_file() && toLowerAscii(entry.path().extension().string()) == ".hdr")
					hdrFiles.push_back(entry.path());
			}
		}
		df::cook::prehashFilesParallel(hdrFiles, projCachePtr);
		size_t skippedProbes = 0;
		for (const auto& hdrPath : hdrFiles)
		{
			std::filesystem::path outDds = cookedTexOutDir / hdrPath.filename();
			outDds.replace_extension(".dds");
			std::filesystem::path outIrrad = cookedTexOutDir / (hdrPath.stem().string() + "_Irradiance.dds");
			const uint64_t hdrHash = df::cook::CookCache::computeRawFileHash(hdrPath, projCachePtr);
			const uint64_t probeSig =
				df::cook::combineHashes(df::cook::combineHashes(hdrHash, static_cast<uint64_t>(bakeQuality)),
					static_cast<uint64_t>(df::cook::kCookerVersion) ^ 0x48445250ULL);
			const std::string vkey = "Assets/Textures/" + hdrPath.filename().string() + "#probe";
			if (projCachePtr && std::filesystem::exists(outDds, ec) && std::filesystem::exists(outIrrad, ec) &&
				projCachePtr->isKeyUpToDate(vkey, probeSig))
			{
				++skippedProbes;
				continue;
			}
			if (df::cook::convolveProbeHDR(hdrPath, outDds, bakeQuality) && projCachePtr)
			{
				projCachePtr->invalidatePathMemo(outDds);
				projCachePtr->invalidatePathMemo(outIrrad);
				projCachePtr->setKeyHash(vkey, probeSig);
			}
		}
		if (skippedProbes > 0)
			std::cout << "[dfcook] Skipped " << skippedProbes << " cached HDR probe convolutions." << std::endl;
	}

	// Engine.pak and Game.pak plus the cook manifest listing every packed asset.
	void writePaks(const CookOptions& opts, const std::filesystem::path& cookedShadersDir,
		const std::filesystem::path& engineContentDir, const std::filesystem::path& cookedBakedDir,
		const std::filesystem::path& projectCookedDir, const std::filesystem::path& pakOutputDir,
		df::cook::CookCache* projCachePtr)
	{
		std::vector<df::cook::CookedAsset> manifestAssets;
		df::cook::createEnginePak(cookedShadersDir, engineContentDir, cookedBakedDir, pakOutputDir / "Engine.pak",
			manifestAssets, projCachePtr);
		df::cook::createGamePak(opts.projectPath, projectCookedDir / "Assets", pakOutputDir / "Game.pak",
			manifestAssets, projCachePtr, opts.keepRawAssets);
		df::cook::writeManifest(pakOutputDir / "cook_manifest.json", manifestAssets);
	}
}

int main(int argc, char** argv)
{
	auto startTime = std::chrono::high_resolution_clock::now();

	std::cout << "========================================" << std::endl;
	std::cout << "  DarkFire Engine Asset Cooker (dfcook) " << std::endl;
	std::cout << "========================================" << std::endl;

	const CookOptions opts = parseCookOptions(argc, argv);

	std::string projectName = opts.projectPath.parent_path().filename().string();
	if (projectName.empty() || projectName == "." || projectName == "..")
		projectName = opts.projectPath.stem().string();
	if (projectName.empty()) projectName = "DefaultProject";

	const std::filesystem::path projectBuildRoot = std::filesystem::path("Build") / projectName;
	const bool separatePackageOut = opts.cookPaks || opts.stageRuntime;
	const std::filesystem::path engineCookedDir =
		(!separatePackageOut && opts.hasExplicitOutput) ? opts.outputDir : std::filesystem::path("Build/Engine/Cooked");
	const std::filesystem::path projectCookedDir =
		(!separatePackageOut && opts.hasExplicitOutput) ? opts.outputDir : (projectBuildRoot / "Cooked");
	const std::filesystem::path pakOutputDir = opts.hasExplicitOutput ? opts.outputDir : projectCookedDir;

	const std::filesystem::path engineShadersDir = "Engine/Shaders";
	const std::filesystem::path engineContentDir = "Engine/Content";
	const std::filesystem::path cookedShadersDir = engineCookedDir / "Shaders";
	const std::filesystem::path cookedContentDir = engineCookedDir / "Content";
	const std::filesystem::path cookedBakedDir = cookedContentDir / "Baked";

	std::cout << "[dfcook] Target Project: " << opts.projectPath.string() << " (" << projectName << ")" << std::endl;
	std::cout << "[dfcook] Engine Cooked:  " << engineCookedDir.string() << std::endl;
	std::cout << "[dfcook] Project Cooked: " << projectCookedDir.string() << std::endl;
	if (separatePackageOut) std::cout << "[dfcook] Package Output: " << pakOutputDir.string() << std::endl;

	const std::filesystem::path engineCachePath = (!separatePackageOut && opts.hasExplicitOutput)
													  ? (opts.outputDir / "Cache" / ".cookcache")
													  : std::filesystem::path("Build/Engine/Cache/.cookcache");
	const std::filesystem::path projectCachePath = (!separatePackageOut && opts.hasExplicitOutput)
													   ? (opts.outputDir / "Cache" / ".cookcache")
													   : (projectBuildRoot / "Cache" / ".cookcache");

	df::cook::CookCache engineCache;
	df::cook::CookCache projectCache;
	if (opts.useCache)
	{
		engineCache.load(engineCachePath);
		if (projectCachePath != engineCachePath) projectCache.load(projectCachePath);
	}
	engineCache.forceRecook = opts.forceRecook;
	projectCache.forceRecook = opts.forceRecook;
	df::cook::CookCache* engCachePtr = opts.useCache ? &engineCache : nullptr;
	df::cook::CookCache* projCachePtr =
		(projectCachePath == engineCachePath) ? engCachePtr : (opts.useCache ? &projectCache : nullptr);

	df::cook::CookCache::ScopedSession engSession(engCachePtr);
	df::cook::CookCache::ScopedSession projSession((projCachePtr != engCachePtr) ? projCachePtr : nullptr);

	if (opts.useCache && std::filesystem::exists(opts.projectPath))
	{
		projectCache.pruneDeletedOutputs(opts.projectPath.parent_path() / "Assets", projectCookedDir / "Assets");
	}

	if (opts.cookShaders && !df::cook::cookShaders(engineShadersDir, cookedShadersDir, engCachePtr))
	{
		std::cerr << "[dfcook] Warning: Some shaders failed compilation!" << std::endl;
	}

	if (opts.cookLighting)
	{
		if (!df::cook::cookLightingIBL(cookedBakedDir, opts.bakeQuality, engCachePtr))
		{
			std::cerr << "[dfcook] Warning: Offline Lighting & IBL baking failed!" << std::endl;
		}
		if (std::filesystem::exists(opts.projectPath))
		{
			cookProjectProbes(opts.projectPath, projectCookedDir, opts.bakeQuality, projCachePtr);
		}
	}

	if (opts.cookTextures)
	{
		df::cook::cookTextures(engineContentDir, cookedContentDir, engCachePtr);
		if (std::filesystem::exists(opts.projectPath))
		{
			df::cook::cookTextures(opts.projectPath.parent_path() / "Assets", projectCookedDir / "Assets",
				projCachePtr);
		}
	}

	if ((opts.cookMeshes || opts.cookTextures || opts.cookPaks) && std::filesystem::exists(opts.projectPath))
	{
		df::cook::cookMeshes(opts.projectPath.parent_path() / "Assets", projectCookedDir / "Assets", projCachePtr);
	}

	if (opts.cookPaks)
	{
		writePaks(opts, cookedShadersDir, engineContentDir, cookedBakedDir, projectCookedDir, pakOutputDir,
			projCachePtr);
	}

	if (opts.stageRuntime)
	{
		stageRuntimeFiles(opts.projectPath, projectName, opts.stageConfig, pakOutputDir, projCachePtr);
	}

	if (opts.useCache)
	{
		engineCache.save(engineCachePath);
		if (projectCachePath != engineCachePath) projectCache.save(projectCachePath);
	}

	auto endTime = std::chrono::high_resolution_clock::now();
	std::chrono::duration<double, std::milli> elapsed = endTime - startTime;
	std::cout << "[dfcook] Cook completed in " << std::fixed << std::setprecision(2) << elapsed.count() << " ms"
			  << std::endl;
	return 0;
}
