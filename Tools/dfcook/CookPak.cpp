#include "CookPak.h"

#include "Engine/Core/VFS/PakFormat.h"

#include <iostream>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <unordered_set>

namespace df::cook
{
	namespace
	{
		struct PakSourceEntry
		{
			std::string vpath;
			std::filesystem::path diskPath;
			uint64_t size = 0;
			uint64_t hash = 0;
		};

		std::string toLowerAscii(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		std::string replaceExtensionLower(const std::string& lowerVPath, const std::string& suffixExt)
		{
			const size_t dotPos = lowerVPath.rfind('.');
			const size_t slashPos = lowerVPath.rfind('/');
			if (dotPos != std::string::npos && (slashPos == std::string::npos || dotPos > slashPos))
			{
				return lowerVPath.substr(0, dotPos) + suffixExt;
			}
			return lowerVPath + suffixExt;
		}

		bool verifyExistingPakHeader(const std::filesystem::path& pakPath, uint32_t expectedEntries)
		{
			std::ifstream f(pakPath, std::ios::binary);
			if (!f.is_open()) return false;
			df::PakHeader hdr{};
			if (!f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) return false;
			return df::hasPakMagic(hdr) && hdr.version == df::kPakCurrentVersion && hdr.entryCount == expectedEntries;
		}

		bool streamEntriesToPak(const std::filesystem::path& pakPath, const std::vector<PakSourceEntry>& entries)
		{
			std::error_code ec;
			std::filesystem::create_directories(pakPath.parent_path(), ec);
			std::filesystem::path tmpPath = pakPath.string() + ".tmp";

			std::ofstream outFile(tmpPath, std::ios::binary | std::ios::trunc);
			if (!outFile.is_open())
			{
				std::cerr << "[dfcook] Error: Failed to create pak file: " << tmpPath.string() << std::endl;
				return false;
			}

			df::PakHeader header = df::makePakHeader(static_cast<uint32_t>(entries.size()), 0);
			outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));

			std::vector<df::PakEntryV2> table;
			table.reserve(entries.size());
			std::vector<uint8_t> raw;
			std::vector<uint8_t> encoded;

			for (const auto& entry : entries)
			{
				raw.clear();
				std::ifstream inFile(entry.diskPath, std::ios::binary);
				if (inFile.is_open())
				{
					raw.assign(std::istreambuf_iterator<char>(inFile), std::istreambuf_iterator<char>());
				}

				df::PakEntryV2 record{};
				record.pathHash = hashPath(entry.vpath);
				record.dataOffset = static_cast<uint64_t>(outFile.tellp());
				record.originalSize = raw.size();
				record.codec = static_cast<uint32_t>(df::encodePakPayload(raw.data(), raw.size(), encoded));
				record.storedSize = encoded.size();
				record.pathLength = static_cast<uint32_t>(entry.vpath.size());
				outFile.write(reinterpret_cast<const char*>(encoded.data()),
					static_cast<std::streamsize>(encoded.size()));
				table.push_back(record);
			}

			header.tableOffset = static_cast<uint64_t>(outFile.tellp());
			for (size_t i = 0; i < table.size(); ++i)
			{
				outFile.write(reinterpret_cast<const char*>(&table[i]), sizeof(table[i]));
				outFile.write(entries[i].vpath.data(), static_cast<std::streamsize>(entries[i].vpath.size()));
			}

			outFile.seekp(0, std::ios::beg);
			outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));
			outFile.flush();
			outFile.close();

			std::filesystem::rename(tmpPath, pakPath, ec);
			if (ec)
			{
				std::filesystem::copy_file(tmpPath, pakPath, std::filesystem::copy_options::overwrite_existing, ec);
				std::error_code ecRem;
				std::filesystem::remove(tmpPath, ecRem);
				if (ec)
				{
					std::cerr << "[dfcook] Error: Failed to finalize pak file: " << pakPath.string() << std::endl;
					return false;
				}
			}

			std::cout << "[dfcook] Created Pak: " << pakPath.filename().string() << " (" << entries.size() << " files, "
					  << header.tableOffset << " payload bytes)" << std::endl;
			return true;
		}

		bool finalizePakFromMap(const std::map<std::string, PakSourceEntry>& entriesMap,
			const std::filesystem::path& outPakPath, const std::string& pakCacheKey,
			std::vector<CookedAsset>& manifestAssets, CookCache* cache)
		{
			std::vector<std::filesystem::path> diskPaths;
			std::vector<PakSourceEntry> sorted;
			diskPaths.reserve(entriesMap.size());
			sorted.reserve(entriesMap.size());
			for (const auto& [k, entry] : entriesMap)
			{
				diskPaths.push_back(entry.diskPath);
				sorted.push_back(entry);
			}

			prehashFilesParallel(diskPaths, cache);

			static constexpr uint64_t kPakSignatureVersion = 102ULL;
			uint64_t pakSig = combineHashes(FNV1A_OFFSET, kPakSignatureVersion);
			std::error_code ec;

			for (auto& entry : sorted)
			{
				entry.size = static_cast<uint64_t>(std::filesystem::file_size(entry.diskPath, ec));
				if (ec) entry.size = 0u;
				entry.hash = CookCache::computeRawFileHash(entry.diskPath, cache);

				pakSig = mixBytes64(pakSig, entry.vpath.data(), entry.vpath.size());
				pakSig = combineHashes(pakSig, entry.hash);
				pakSig = combineHashes(pakSig, entry.size);
				manifestAssets.push_back({entry.vpath, entry.size, entry.hash});
			}

			if (cache && std::filesystem::exists(outPakPath, ec) && cache->isKeyUpToDate(pakCacheKey, pakSig) &&
				verifyExistingPakHeader(outPakPath, static_cast<uint32_t>(sorted.size())))
			{
				std::cout << "[dfcook] Pak up to date (hash-cached): " << outPakPath.filename().string() << " ("
						  << sorted.size() << " files)" << std::endl;
				return true;
			}

			if (!streamEntriesToPak(outPakPath, sorted)) return false;

			if (cache)
			{
				cache->invalidatePathMemo(outPakPath);
				cache->setKeyHash(pakCacheKey, pakSig);
			}
			return true;
		}
	}

	bool writePakArchive(const std::filesystem::path& pakPath,
		const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files,
		std::vector<CookedAsset>& manifestAssets)
	{
		std::error_code ec;
		std::filesystem::create_directories(pakPath.parent_path(), ec);
		std::ofstream outFile(pakPath, std::ios::binary | std::ios::trunc);
		if (!outFile.is_open())
		{
			std::cerr << "[dfcook] Error: Failed to create pak file: " << pakPath.string() << std::endl;
			return false;
		}

		df::PakHeader header = df::makePakHeader(static_cast<uint32_t>(files.size()), 0);
		outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));

		std::vector<std::pair<df::PakEntryV2, std::string>> records;
		records.reserve(files.size());
		std::vector<uint8_t> encoded;

		for (const auto& [vpath, data] : files)
		{
			std::string norm = normalizeVirtualPath(vpath);
			df::PakEntryV2 record{};
			record.pathHash = hashPath(norm);
			record.dataOffset = static_cast<uint64_t>(outFile.tellp());
			record.originalSize = data.size();
			record.codec = static_cast<uint32_t>(df::encodePakPayload(data.data(), data.size(), encoded));
			record.storedSize = encoded.size();
			record.pathLength = static_cast<uint32_t>(norm.size());
			outFile.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
			manifestAssets.push_back({norm, data.size(), record.pathHash});
			records.emplace_back(record, std::move(norm));
		}

		header.tableOffset = static_cast<uint64_t>(outFile.tellp());
		for (const auto& [record, path] : records)
		{
			outFile.write(reinterpret_cast<const char*>(&record), sizeof(record));
			outFile.write(path.data(), static_cast<std::streamsize>(path.size()));
		}

		outFile.seekp(0, std::ios::beg);
		outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));
		outFile.close();

		std::cout << "[dfcook] Created Pak: " << pakPath.filename().string() << " (" << files.size() << " files, "
				  << header.tableOffset << " payload bytes)" << std::endl;
		return true;
	}

	bool createEnginePak(const std::filesystem::path& cookedShadersDir, const std::filesystem::path& engineContentDir,
		const std::filesystem::path& bakedContentDir, const std::filesystem::path& outPakPath,
		std::vector<CookedAsset>& manifestAssets, CookCache* cache)
	{
		std::map<std::string, PakSourceEntry> entriesMap;
		std::error_code ec;

		auto insertEntry = [&](const std::string& rawVPath, const std::filesystem::path& diskPath)
		{
			std::string norm = normalizeVirtualPath(rawVPath);
			std::string lower = toLowerAscii(norm);
			entriesMap.insert_or_assign(std::move(lower), PakSourceEntry{std::move(norm), diskPath, 0u, 0u});
		};

		if (std::filesystem::exists(cookedShadersDir, ec))
		{
			for (const auto& entry : std::filesystem::directory_iterator(cookedShadersDir, ec))
			{
				if (entry.is_regular_file() && toLowerAscii(entry.path().extension().string()) == ".cso")
				{
					insertEntry("/Shaders/" + entry.path().filename().string(), entry.path());
				}
			}
		}

		if (std::filesystem::exists(engineContentDir, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(engineContentDir, ec))
			{
				if (entry.is_regular_file())
				{
					std::string rel = std::filesystem::relative(entry.path(), engineContentDir, ec).generic_string();
					insertEntry("/Content/" + rel, entry.path());
				}
			}
		}

		if (std::filesystem::exists(bakedContentDir, ec))
		{
			for (const auto& entry : std::filesystem::directory_iterator(bakedContentDir, ec))
			{
				if (entry.is_regular_file() && toLowerAscii(entry.path().extension().string()) == ".dds")
				{
					insertEntry("/Content/Baked/" + entry.path().filename().string(), entry.path());
				}
			}
		}

		return finalizePakFromMap(entriesMap, outPakPath, "/Pak/Engine.pak", manifestAssets, cache);
	}

	bool createGamePak(const std::filesystem::path& projectFilePath, const std::filesystem::path& cookedAssetsDir,
		const std::filesystem::path& outPakPath, std::vector<CookedAsset>& manifestAssets, CookCache* cache,
		bool keepRawAssets)
	{
		std::map<std::string, PakSourceEntry> entriesMap;
		std::unordered_set<std::string> cookedVPathsLower;
		std::error_code ec;
		const std::filesystem::path projectDir = projectFilePath.parent_path();

		auto insertEntry = [&](const std::string& rawVPath, const std::filesystem::path& diskPath)
		{
			std::string norm = normalizeVirtualPath(rawVPath);
			std::string lower = toLowerAscii(norm);
			entriesMap.insert_or_assign(std::move(lower), PakSourceEntry{std::move(norm), diskPath, 0u, 0u});
		};

		std::vector<std::pair<std::string, std::filesystem::path>> cookedFiles;
		if (std::filesystem::exists(cookedAssetsDir, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(cookedAssetsDir, ec))
			{
				if (!entry.is_regular_file()) continue;
				const std::string ext = toLowerAscii(entry.path().extension().string());
				if (ext == ".dds" || ext == ".dfmesh")
				{
					std::string norm = normalizeVirtualPath(
						"/Assets/" + std::filesystem::relative(entry.path(), cookedAssetsDir, ec).generic_string());
					cookedVPathsLower.insert(toLowerAscii(norm));
					cookedFiles.emplace_back(std::move(norm), entry.path());
				}
			}
		}

		if (std::filesystem::exists(projectFilePath, ec))
		{
			insertEntry("/Project.dfproj", projectFilePath);
		}

		const std::filesystem::path scenesDir = projectDir / "Scenes";
		if (std::filesystem::exists(scenesDir, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(scenesDir, ec))
			{
				if (entry.is_regular_file() && toLowerAscii(entry.path().extension().string()) == ".scene")
				{
					insertEntry("/" + std::filesystem::relative(entry.path(), projectDir, ec).generic_string(),
						entry.path());
				}
			}
		}

		const std::filesystem::path assetsDir = projectDir / "Assets";
		if (std::filesystem::exists(assetsDir, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(assetsDir, ec))
			{
				if (!entry.is_regular_file()) continue;
				const std::string norm = normalizeVirtualPath(
					"/" + std::filesystem::relative(entry.path(), projectDir, ec).generic_string());
				const std::string lower = toLowerAscii(norm);
				const std::string ext = toLowerAscii(entry.path().extension().string());

				if (!keepRawAssets)
				{
					if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp")
					{
						if (cookedVPathsLower.count(replaceExtensionLower(lower, ".dds")) > 0) continue;
					}
					else if (ext == ".hdr")
					{
						const std::string ddsKey = replaceExtensionLower(lower, ".dds");
						const std::string irrKey = replaceExtensionLower(lower, "_irradiance.dds");
						if (cookedVPathsLower.count(ddsKey) > 0 && cookedVPathsLower.count(irrKey) > 0) continue;
					}
				}
				entriesMap[lower] = {norm, entry.path(), 0u, 0u};
			}
		}

		for (const auto& [norm, diskPath] : cookedFiles)
		{
			entriesMap[toLowerAscii(norm)] = {norm, diskPath, 0u, 0u};
		}

		return finalizePakFromMap(entriesMap, outPakPath, "/Pak/Game.pak", manifestAssets, cache);
	}

	void writeManifest(const std::filesystem::path& manifestPath, const std::vector<CookedAsset>& assets)
	{
		std::ostringstream oss;
		oss << "{\n  \"engine_version\": \"2.0.0\",\n  \"asset_count\": " << assets.size() << ",\n  \"assets\": [\n";
		for (size_t i = 0; i < assets.size(); ++i)
		{
			const auto& a = assets[i];
			oss << "    {\n      \"virtual_path\": \"" << a.virtualPath << "\",\n      \"size\": " << a.size
				<< ",\n      \"hash\": " << a.hash << "\n    }" << (i + 1 < assets.size() ? "," : "") << "\n";
		}
		oss << "  ]\n}\n";
		const std::string content = oss.str();

		const uint64_t newHash = mixBytes64(FNV1A_OFFSET, content.data(), content.size());
		if (std::filesystem::exists(manifestPath))
		{
			const auto existing = readDiskFile(manifestPath);
			if (!existing.empty() && mixBytes64(FNV1A_OFFSET, existing.data(), existing.size()) == newHash)
			{
				return;
			}
		}

		std::ofstream f(manifestPath, std::ios::trunc);
		if (f.is_open()) f.write(content.data(), static_cast<std::streamsize>(content.size()));
	}
}
