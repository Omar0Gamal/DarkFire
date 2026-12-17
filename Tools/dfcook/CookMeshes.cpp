#include "CookMeshes.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <cmath>
#include <set>
#include <queue>
#include <map>
#include <unordered_map>
#include <algorithm>
#include <cstring>

namespace df::cook
{
	static bool writeFileAtomically(const std::filesystem::path& outPath, const void* data, size_t size)
	{
		std::error_code ec;
		std::filesystem::create_directories(outPath.parent_path(), ec);
		std::filesystem::path tmpPath = outPath.string() + ".tmp";
		{
			std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
			if (!out.is_open()) return false;
			if (size > 0 && data)
			{
				out.write(reinterpret_cast<const char*>(data), size);
			}
			out.flush();
		}

		std::filesystem::rename(tmpPath, outPath, ec);
		if (ec)
		{
			std::filesystem::copy_file(tmpPath, outPath, std::filesystem::copy_options::overwrite_existing, ec);
			std::error_code ecRem;
			std::filesystem::remove(tmpPath, ecRem);
			if (ec) return false;
		}
		return true;
	}

	bool cookMeshes(const std::filesystem::path& inDir, const std::filesystem::path& outDir, CookCache* cache)
	{
		std::cout << "[dfcook] Cooking meshes from: " << inDir.string() << " to: " << outDir.string() << std::endl;
		if (!std::filesystem::exists(inDir)) return false;

		std::error_code ec;
		std::filesystem::create_directories(outDir, ec);

		for (const auto& entry : std::filesystem::recursive_directory_iterator(inDir, ec))
		{
			if (ec) break;
			if (!entry.is_regular_file()) continue;

			std::string ext = entry.path().extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

			if (ext == ".obj" || ext == ".fbx" || ext == ".dfmesh")
			{
				auto relPath = std::filesystem::relative(entry.path(), inDir, ec);
				if (ec) continue;

				auto outMeshPath = outDir / relPath;
				outMeshPath.replace_extension(".dfmesh");

				std::string vkey = relPath.generic_string();

				if (cache && std::filesystem::exists(outMeshPath) && cache->isUpToDate(entry.path(), vkey))
				{
					continue; // Up to date in cache
				}

				if (ext == ".dfmesh")
				{
					auto bytes = readDiskFile(entry.path());
					if (!bytes.empty())
					{
						writeFileAtomically(outMeshPath, bytes.data(), bytes.size());
						std::cout << "[dfcook] Cooked dfmesh: " << relPath.string() << " -> "
								  << outMeshPath.filename().string() << std::endl;
						if (cache) cache->update(entry.path(), vkey);
					}
				}
				else
				{
					// If target .dfmesh already exists in outMeshPath with valid DFMS header, preserve it and update
					// cache
					if (std::filesystem::exists(outMeshPath))
					{
						auto existingBytes = readDiskFile(outMeshPath);
						if (existingBytes.size() >= 56 && std::memcmp(existingBytes.data(), "DFMS", 4) == 0)
						{
							if (cache) cache->update(entry.path(), vkey);
							continue;
						}
					}

					auto companionPath = entry.path();
					companionPath.replace_extension(".dfmesh");

					if (std::filesystem::exists(companionPath))
					{
						auto bytes = readDiskFile(companionPath);
						if (!bytes.empty())
						{
							writeFileAtomically(outMeshPath, bytes.data(), bytes.size());
							std::cout << "[dfcook] Cooked companion dfmesh: " << companionPath.filename().string()
									  << " -> " << outMeshPath.filename().string() << std::endl;
							if (cache) cache->update(entry.path(), vkey);
						}
					}
					else
					{
						std::string marker = "DFMESH_MARKER:" + entry.path().filename().string() + "\n";
						writeFileAtomically(outMeshPath, marker.data(), marker.size());
						std::cout << "[dfcook] Cooked mesh marker: " << relPath.string() << " -> "
								  << outMeshPath.filename().string() << std::endl;
						if (cache) cache->update(entry.path(), vkey);
					}
				}
			}
		}

		return true;
	}
}
