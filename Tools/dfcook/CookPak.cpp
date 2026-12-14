#include "CookPak.h"

#include <iostream>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <unordered_set>

namespace dfcook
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

		std::string ToLowerAscii(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		std::string ReplaceExtensionLower(const std::string& lowerVPath, const std::string& suffixExt)
		{
			const size_t dotPos = lowerVPath.rfind('.');
			const size_t slashPos = lowerVPath.rfind('/');
			if (dotPos != std::string::npos && (slashPos == std::string::npos || dotPos > slashPos))
			{
				return lowerVPath.substr(0, dotPos) + suffixExt;
			}
			return lowerVPath + suffixExt;
		}

		bool VerifyExistingPakHeader(const std::filesystem::path& pakPath, uint32_t expectedEntries)
		{
			std::ifstream f(pakPath, std::ios::binary);
			if (!f.is_open()) return false;
			PakHeader hdr{};
			if (!f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) return false;
			return std::memcmp(hdr.magic, "DFPK", 4) == 0 && hdr.version == 1u && hdr.entryCount == expectedEntries;
		}

		bool StreamEntriesToPak(
			const std::filesystem::path& pakPath,
			const std::vector<PakSourceEntry>& entries)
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

			PakHeader header{};
			std::memcpy(header.magic, "DFPK", 4);
			header.version = 1u;
			header.entryCount = static_cast<uint32_t>(entries.size());
			header.tableOffset = 0u;
			outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));

			struct TableRow
			{
				uint64_t hash;
				uint64_t offset;
				uint64_t size;
				std::string path;
			};
			std::vector<TableRow> table;
			table.reserve(entries.size());

			constexpr size_t kChunkSize = 1u << 20;
			std::vector<char> ioBuf(kChunkSize);

			for (const auto& entry : entries)
			{
				const uint64_t pathHash = HashPath(entry.vpath);
				const uint64_t offset = static_cast<uint64_t>(outFile.tellp());
				uint64_t written = 0u;

				std::ifstream inFile(entry.diskPath, std::ios::binary);
				if (inFile.is_open())
				{
					while (inFile.read(ioBuf.data(), static_cast<std::streamsize>(ioBuf.size())) || inFile.gcount() > 0)
					{
						const std::streamsize count = inFile.gcount();
						if (count > 0)
						{
							outFile.write(ioBuf.data(), count);
							written += static_cast<uint64_t>(count);
						}
					}
				}
				table.push_back({ pathHash, offset, written, entry.vpath });
			}

			header.tableOffset = static_cast<uint64_t>(outFile.tellp());
			for (const auto& row : table)
			{
				PakDiskEntry diskEntry{};
				diskEntry.pathHash = row.hash;
				diskEntry.dataOffset = row.offset;
				diskEntry.dataSize = row.size;
				diskEntry.pathLength = static_cast<uint32_t>(row.path.size());
				outFile.write(reinterpret_cast<const char*>(&diskEntry), sizeof(diskEntry));
				outFile.write(row.path.data(), diskEntry.pathLength);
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

			std::cout << "[dfcook] Created Pak: " << pakPath.filename().string()
			          << " (" << entries.size() << " files, " << header.tableOffset << " payload bytes)" << std::endl;
			return true;
		}

		bool FinalizePakFromMap(
			const std::map<std::string, PakSourceEntry>& entriesMap,
			const std::filesystem::path& outPakPath,
			const std::string& pakCacheKey,
			std::vector<CookedAsset>& manifestAssets,
			CookCache* cache)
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

			PrehashFilesParallel(diskPaths, cache);

			static constexpr uint64_t kPakSignatureVersion = 102ULL;
			uint64_t pakSig = CombineHashes(FNV1A_OFFSET, kPakSignatureVersion);
			std::error_code ec;

			for (auto& entry : sorted)
			{
				entry.size = static_cast<uint64_t>(std::filesystem::file_size(entry.diskPath, ec));
				if (ec) entry.size = 0u;
				entry.hash = CookCache::ComputeRawFileHash(entry.diskPath, cache);

				pakSig = MixBytes64(pakSig, entry.vpath.data(), entry.vpath.size());
				pakSig = CombineHashes(pakSig, entry.hash);
				pakSig = CombineHashes(pakSig, entry.size);
				manifestAssets.push_back({ entry.vpath, entry.size, entry.hash });
			}

			if (cache && std::filesystem::exists(outPakPath, ec) &&
			    cache->isKeyUpToDate(pakCacheKey, pakSig) &&
			    VerifyExistingPakHeader(outPakPath, static_cast<uint32_t>(sorted.size())))
			{
				std::cout << "[dfcook] Pak up to date (hash-cached): " << outPakPath.filename().string()
				          << " (" << sorted.size() << " files)" << std::endl;
				return true;
			}

			if (!StreamEntriesToPak(outPakPath, sorted)) return false;

			if (cache)
			{
				cache->invalidatePathMemo(outPakPath);
				cache->setKeyHash(pakCacheKey, pakSig);
			}
			return true;
		}
	}

	bool WritePakArchive(
		const std::filesystem::path& pakPath,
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

		PakHeader header{};
		std::memcpy(header.magic, "DFPK", 4);
		header.version = 1u;
		header.entryCount = static_cast<uint32_t>(files.size());
		header.tableOffset = 0u;
		outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));

		struct EntryInfo { uint64_t hash, offset, size; std::string path; };
		std::vector<EntryInfo> entries;
		entries.reserve(files.size());

		for (const auto& [vpath, data] : files)
		{
			std::string norm = NormalizeVirtualPath(vpath);
			uint64_t hash = HashPath(norm);
			uint64_t offset = static_cast<uint64_t>(outFile.tellp());
			uint64_t size = static_cast<uint64_t>(data.size());
			if (!data.empty()) outFile.write(reinterpret_cast<const char*>(data.data()), size);
			entries.push_back({ hash, offset, size, norm });
			manifestAssets.push_back({ norm, size, hash });
		}

		header.tableOffset = static_cast<uint64_t>(outFile.tellp());
		for (const auto& entry : entries)
		{
			PakDiskEntry diskEntry{ entry.hash, entry.offset, entry.size, static_cast<uint32_t>(entry.path.size()) };
			outFile.write(reinterpret_cast<const char*>(&diskEntry), sizeof(diskEntry));
			outFile.write(entry.path.data(), diskEntry.pathLength);
		}

		outFile.seekp(0, std::ios::beg);
		outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));
		outFile.close();

		std::cout << "[dfcook] Created Pak: " << pakPath.filename().string() << " (" << files.size() << " files, " << header.tableOffset << " payload bytes)" << std::endl;
		return true;
	}

	bool CreateEnginePak(
		const std::filesystem::path& cookedShadersDir,
		const std::filesystem::path& engineContentDir,
		const std::filesystem::path& bakedContentDir,
		const std::filesystem::path& outPakPath,
		std::vector<CookedAsset>& manifestAssets,
		CookCache* cache)
	{
		std::map<std::string, PakSourceEntry> entriesMap;
		std::error_code ec;

		auto insertEntry = [&](const std::string& rawVPath, const std::filesystem::path& diskPath) {
			std::string norm = NormalizeVirtualPath(rawVPath);
			std::string lower = ToLowerAscii(norm);
			entriesMap.insert_or_assign(std::move(lower), PakSourceEntry{ std::move(norm), diskPath, 0u, 0u });
		};

		if (std::filesystem::exists(cookedShadersDir, ec))
		{
			for (const auto& entry : std::filesystem::directory_iterator(cookedShadersDir, ec))
			{
				if (entry.is_regular_file() && ToLowerAscii(entry.path().extension().string()) == ".cso")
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
				if (entry.is_regular_file() && ToLowerAscii(entry.path().extension().string()) == ".dds")
				{
					insertEntry("/Content/Baked/" + entry.path().filename().string(), entry.path());
				}
			}
		}

		return FinalizePakFromMap(entriesMap, outPakPath, "/Pak/Engine.pak", manifestAssets, cache);
	}

	bool CreateGamePak(
		const std::filesystem::path& projectFilePath,
		const std::filesystem::path& cookedAssetsDir,
		const std::filesystem::path& outPakPath,
		std::vector<CookedAsset>& manifestAssets,
		CookCache* cache,
		bool keepRawAssets)
	{
		std::map<std::string, PakSourceEntry> entriesMap;
		std::unordered_set<std::string> cookedVPathsLower;
		std::error_code ec;
		const std::filesystem::path projectDir = projectFilePath.parent_path();

		auto insertEntry = [&](const std::string& rawVPath, const std::filesystem::path& diskPath) {
			std::string norm = NormalizeVirtualPath(rawVPath);
			std::string lower = ToLowerAscii(norm);
			entriesMap.insert_or_assign(std::move(lower), PakSourceEntry{ std::move(norm), diskPath, 0u, 0u });
		};

		std::vector<std::pair<std::string, std::filesystem::path>> cookedFiles;
		if (std::filesystem::exists(cookedAssetsDir, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(cookedAssetsDir, ec))
			{
				if (!entry.is_regular_file()) continue;
				const std::string ext = ToLowerAscii(entry.path().extension().string());
				if (ext == ".dds" || ext == ".dfmesh")
				{
					std::string norm = NormalizeVirtualPath("/Assets/" + std::filesystem::relative(entry.path(), cookedAssetsDir, ec).generic_string());
					cookedVPathsLower.insert(ToLowerAscii(norm));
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
				if (entry.is_regular_file() && ToLowerAscii(entry.path().extension().string()) == ".scene")
				{
					insertEntry("/" + std::filesystem::relative(entry.path(), projectDir, ec).generic_string(), entry.path());
				}
			}
		}

		const std::filesystem::path assetsDir = projectDir / "Assets";
		if (std::filesystem::exists(assetsDir, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(assetsDir, ec))
			{
				if (!entry.is_regular_file()) continue;
				const std::string norm = NormalizeVirtualPath("/" + std::filesystem::relative(entry.path(), projectDir, ec).generic_string());
				const std::string lower = ToLowerAscii(norm);
				const std::string ext = ToLowerAscii(entry.path().extension().string());

				if (!keepRawAssets)
				{
					if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp")
					{
						if (cookedVPathsLower.count(ReplaceExtensionLower(lower, ".dds")) > 0) continue;
					}
					else if (ext == ".hdr")
					{
						const std::string ddsKey = ReplaceExtensionLower(lower, ".dds");
						const std::string irrKey = ReplaceExtensionLower(lower, "_irradiance.dds");
						if (cookedVPathsLower.count(ddsKey) > 0 && cookedVPathsLower.count(irrKey) > 0) continue;
					}
				}
				entriesMap[lower] = { norm, entry.path(), 0u, 0u };
			}
		}

		for (const auto& [norm, diskPath] : cookedFiles)
		{
			entriesMap[ToLowerAscii(norm)] = { norm, diskPath, 0u, 0u };
		}

		return FinalizePakFromMap(entriesMap, outPakPath, "/Pak/Game.pak", manifestAssets, cache);
	}

	void WriteManifest(const std::filesystem::path& manifestPath, const std::vector<CookedAsset>& assets)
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

		const uint64_t newHash = MixBytes64(FNV1A_OFFSET, content.data(), content.size());
		if (std::filesystem::exists(manifestPath))
		{
			const auto existing = ReadDiskFile(manifestPath);
			if (!existing.empty() && MixBytes64(FNV1A_OFFSET, existing.data(), existing.size()) == newHash)
			{
				return;
			}
		}

		std::ofstream f(manifestPath, std::ios::trunc);
		if (f.is_open()) f.write(content.data(), static_cast<std::streamsize>(content.size()));
	}
}
