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
}

int main(int argc, char** argv)
{
	auto startTime = std::chrono::high_resolution_clock::now();

	std::cout << "========================================" << std::endl;
	std::cout << "  DarkFire Engine Asset Cooker (dfcook) " << std::endl;
	std::cout << "========================================" << std::endl;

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

	for (int i = 1; i < argc; ++i)
	{
		std::string arg = argv[i];
		if (arg == "--project" && i + 1 < argc) projectPath = argv[++i];
		else if ((arg == "--output" || arg == "--pak-dir") && i + 1 < argc)
		{
			outputDir = argv[++i];
			hasExplicitOutput = true;
		}
		else if (arg == "--shaders") cookShaders = true;
		else if (arg == "--textures") cookTextures = true;
		else if (arg == "--meshes") cookMeshes = true;
		else if (arg == "--pak" || arg == "--paks") cookPaks = true;
		else if (arg == "--ibl" || arg == "--lighting") cookLighting = true;
		else if ((arg == "--bake-quality" || arg == "-bq") && i + 1 < argc)
		{
			std::string qStr = toLowerAscii(argv[++i]);
			if (qStr == "fast" || qStr == "0") bakeQuality = df::cook::BakeQuality::Fast;
			else if (qStr == "balanced" || qStr == "1") bakeQuality = df::cook::BakeQuality::Balanced;
			else bakeQuality = df::cook::BakeQuality::Production;
		}
		else if (arg == "--cache") useCache = true;
		else if (arg == "--force")
		{
			useCache = true;
			forceRecook = true;
		}
		else if (arg == "--no-cache") useCache = false;
		else if (arg == "--keep-raw") keepRawAssets = true;
		else if (arg == "--stage")
		{
			stageRuntime = true;
			if (i + 1 < argc && argv[i + 1][0] != '-') stageConfig = argv[++i];
		}
		else if (arg == "--all")
		{
			cookShaders = cookTextures = cookMeshes = cookPaks = cookLighting = true;
		}
		else if (!arg.starts_with("--") && i == 1) projectPath = arg;
		else if (!arg.starts_with("--") && i == 2)
		{
			outputDir = arg;
			hasExplicitOutput = true;
		}
	}

	if (!cookShaders && !cookTextures && !cookPaks && !cookLighting && !cookMeshes)
	{
		cookShaders = cookTextures = cookMeshes = cookPaks = cookLighting = true;
	}
	if (cookShaders || cookPaks) cookLighting = true;

	std::string projectName = projectPath.parent_path().filename().string();
	if (projectName.empty() || projectName == "." || projectName == "..") projectName = projectPath.stem().string();
	if (projectName.empty()) projectName = "DefaultProject";

	const std::filesystem::path projectBuildRoot = std::filesystem::path("Build") / projectName;
	const bool separatePackageOut = cookPaks || stageRuntime;
	const std::filesystem::path engineCookedDir =
		(!separatePackageOut && hasExplicitOutput) ? outputDir : std::filesystem::path("Build/Engine/Cooked");
	const std::filesystem::path projectCookedDir =
		(!separatePackageOut && hasExplicitOutput) ? outputDir : (projectBuildRoot / "Cooked");
	const std::filesystem::path pakOutputDir = hasExplicitOutput ? outputDir : projectCookedDir;

	const std::filesystem::path engineShadersDir = "Engine/Shaders";
	const std::filesystem::path engineContentDir = "Engine/Content";
	const std::filesystem::path cookedShadersDir = engineCookedDir / "Shaders";
	const std::filesystem::path cookedContentDir = engineCookedDir / "Content";
	const std::filesystem::path cookedBakedDir = cookedContentDir / "Baked";

	std::cout << "[dfcook] Target Project: " << projectPath.string() << " (" << projectName << ")" << std::endl;
	std::cout << "[dfcook] Engine Cooked:  " << engineCookedDir.string() << std::endl;
	std::cout << "[dfcook] Project Cooked: " << projectCookedDir.string() << std::endl;
	if (separatePackageOut) std::cout << "[dfcook] Package Output: " << pakOutputDir.string() << std::endl;

	const std::filesystem::path engineCachePath = (!separatePackageOut && hasExplicitOutput)
													  ? (outputDir / "Cache" / ".cookcache")
													  : std::filesystem::path("Build/Engine/Cache/.cookcache");
	const std::filesystem::path projectCachePath = (!separatePackageOut && hasExplicitOutput)
													   ? (outputDir / "Cache" / ".cookcache")
													   : (projectBuildRoot / "Cache" / ".cookcache");

	df::cook::CookCache engineCache;
	df::cook::CookCache projectCache;
	if (useCache)
	{
		engineCache.load(engineCachePath);
		if (projectCachePath != engineCachePath) projectCache.load(projectCachePath);
	}
	engineCache.forceRecook = forceRecook;
	projectCache.forceRecook = forceRecook;
	df::cook::CookCache* engCachePtr = useCache ? &engineCache : nullptr;
	df::cook::CookCache* projCachePtr =
		(projectCachePath == engineCachePath) ? engCachePtr : (useCache ? &projectCache : nullptr);

	df::cook::CookCache::ScopedSession engSession(engCachePtr);
	df::cook::CookCache::ScopedSession projSession((projCachePtr != engCachePtr) ? projCachePtr : nullptr);

	if (useCache && std::filesystem::exists(projectPath))
	{
		projectCache.pruneDeletedOutputs(projectPath.parent_path() / "Assets", projectCookedDir / "Assets");
	}

	if (cookShaders && !df::cook::cookShaders(engineShadersDir, cookedShadersDir, engCachePtr))
	{
		std::cerr << "[dfcook] Warning: Some shaders failed compilation!" << std::endl;
	}

	if (cookLighting)
	{
		if (!df::cook::cookLightingIBL(cookedBakedDir, bakeQuality, engCachePtr))
		{
			std::cerr << "[dfcook] Warning: Offline Lighting & IBL baking failed!" << std::endl;
		}
		if (std::filesystem::exists(projectPath))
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
	}

	if (cookTextures)
	{
		df::cook::cookTextures(engineContentDir, cookedContentDir, engCachePtr);
		if (std::filesystem::exists(projectPath))
		{
			df::cook::cookTextures(projectPath.parent_path() / "Assets", projectCookedDir / "Assets", projCachePtr);
		}
	}

	if ((cookMeshes || cookTextures || cookPaks) && std::filesystem::exists(projectPath))
	{
		df::cook::cookMeshes(projectPath.parent_path() / "Assets", projectCookedDir / "Assets", projCachePtr);
	}

	if (cookPaks)
	{
		std::vector<df::cook::CookedAsset> manifestAssets;
		df::cook::createEnginePak(cookedShadersDir, engineContentDir, cookedBakedDir, pakOutputDir / "Engine.pak",
			manifestAssets, projCachePtr);
		df::cook::createGamePak(projectPath, projectCookedDir / "Assets", pakOutputDir / "Game.pak", manifestAssets,
			projCachePtr, keepRawAssets);
		df::cook::writeManifest(pakOutputDir / "cook_manifest.json", manifestAssets);
	}

	if (stageRuntime)
	{
		stageRuntimeFiles(projectPath, projectName, stageConfig, pakOutputDir, projCachePtr);
	}

	if (useCache)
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
