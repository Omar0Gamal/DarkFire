#pragma once

#include "CookCommon.h"
#include <filesystem>
#include <vector>
#include <utility>

namespace dfcook
{
	bool WritePakArchive(
		const std::filesystem::path& pakPath,
		const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files,
		std::vector<CookedAsset>& manifestAssets);

	bool CreateEnginePak(
		const std::filesystem::path& cookedShadersDir,
		const std::filesystem::path& engineContentDir,
		const std::filesystem::path& bakedContentDir,
		const std::filesystem::path& outPakPath,
		std::vector<CookedAsset>& manifestAssets,
		CookCache* cache = nullptr);

	inline bool CreateEnginePak(
		const std::filesystem::path& cookedShadersDir,
		const std::filesystem::path& engineContentDir,
		const std::filesystem::path& outPakPath,
		std::vector<CookedAsset>& manifestAssets)
	{
		return CreateEnginePak(
			cookedShadersDir,
			engineContentDir,
			outPakPath.parent_path() / "Content" / "Baked",
			outPakPath,
			manifestAssets,
			nullptr);
	}

	bool CreateGamePak(
		const std::filesystem::path& projectFilePath,
		const std::filesystem::path& cookedAssetsDir,
		const std::filesystem::path& outPakPath,
		std::vector<CookedAsset>& manifestAssets,
		CookCache* cache = nullptr,
		bool keepRawAssets = false);

	inline bool CreateGamePak(
		const std::filesystem::path& projectFilePath,
		const std::filesystem::path& outPakPath,
		std::vector<CookedAsset>& manifestAssets)
	{
		return CreateGamePak(
			projectFilePath,
			outPakPath.parent_path() / "Assets",
			outPakPath,
			manifestAssets,
			nullptr,
			false);
	}
}
