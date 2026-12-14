#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <mutex>
#include <thread>
#include <atomic>

namespace dfcook
{
#pragma pack(push, 1)
	struct PakHeader
	{
		char magic[4];          // "DFPK"
		uint32_t version;       // 1
		uint32_t entryCount;    // Number of entries
		uint64_t tableOffset;   // Offset to entry table
	};

	struct PakDiskEntry
	{
		uint64_t pathHash;
		uint64_t dataOffset;
		uint64_t dataSize;
		uint32_t pathLength;
	};
#pragma pack(pop)

	static constexpr uint64_t FNV1A_OFFSET = 14695981039346656037ULL;
	static constexpr uint64_t FNV1A_PRIME = 1099511628211ULL;
	static constexpr uint32_t kCookerVersion = 3u;

	inline uint64_t MixBytes64(uint64_t h, const void* data, size_t len) noexcept
	{
		const uint8_t* p = static_cast<const uint8_t*>(data);
		size_t i = 0;
		uint64_t h1 = h ^ 0x9E3779B97F4A7C15ULL;
		for (; i + 8 <= len; i += 8)
		{
			uint64_t w = 0;
			std::memcpy(&w, p + i, 8);
			h = (h ^ w) * 0xBF58476D1CE4E5B9ULL;
			h1 = (h1 ^ (w ^ (w >> 30))) * 0x94D049BB133111EBULL;
		}
		for (; i < len; ++i)
		{
			h = (h ^ static_cast<uint64_t>(p[i])) * FNV1A_PRIME;
		}
		h ^= h1 ^ (h1 >> 31);
		h *= 0x9E3779B97F4A7C15ULL;
		h ^= h >> 27;
		return h ? h : 1ULL;
	}

	inline uint64_t CombineHashes(uint64_t a, uint64_t b) noexcept
	{
		const uint64_t buf[2] = { a, b };
		return MixBytes64(FNV1A_OFFSET, buf, sizeof(buf));
	}

	inline uint64_t HashPath(std::string_view path) noexcept
	{
		uint64_t hash = FNV1A_OFFSET;
		for (char c : path)
		{
			char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : (c == '\\' ? '/' : c);
			hash ^= static_cast<uint64_t>(static_cast<uint8_t>(lower));
			hash *= FNV1A_PRIME;
		}
		return hash;
	}

	inline std::string NormalizeVirtualPath(std::string_view path)
	{
		std::string result(path);
		std::replace(result.begin(), result.end(), '\\', '/');
		if (!result.empty() && result.front() != '/')
		{
			result.insert(result.begin(), '/');
		}
		return result;
	}

	struct CookedAsset
	{
		std::string virtualPath;
		uint64_t size = 0;
		uint64_t hash = 0;
	};

	enum class BakeQuality
	{
		Fast = 0,
		Balanced = 1,
		Production = 2
	};

	// 64-bit Content-Hash Incremental Cook Cache (Milestone 8.2+)
	struct CookCache
	{
		struct ShaderNode
		{
			uint64_t selfHash = 0;
			std::vector<std::filesystem::path> includes;
		};

		std::unordered_map<std::string, uint64_t> hashes;
		bool forceRecook = false;
		bool sessionActive = false;
		mutable std::mutex memoMutex;
		mutable std::unordered_map<std::string, uint64_t> rawHashMemo;
		mutable std::unordered_map<std::string, ShaderNode> shaderNodeMemo;

		struct ScopedSession
		{
			CookCache* cache = nullptr;
			explicit ScopedSession(CookCache* c) : cache(c) { if (cache) cache->beginSession(); }
			~ScopedSession() { if (cache) cache->endSession(); }
			ScopedSession(const ScopedSession&) = delete;
			ScopedSession& operator=(const ScopedSession&) = delete;
		};

		void beginSession()
		{
			std::lock_guard<std::mutex> lk(memoMutex);
			sessionActive = true;
			rawHashMemo.clear();
			shaderNodeMemo.clear();
		}

		void endSession()
		{
			std::lock_guard<std::mutex> lk(memoMutex);
			sessionActive = false;
			rawHashMemo.clear();
			shaderNodeMemo.clear();
		}

		inline static std::string CanonicalPathKey(const std::filesystem::path& path)
		{
			std::error_code ec;
			std::filesystem::path c = std::filesystem::weakly_canonical(path, ec);
			std::string key = ec ? path.lexically_normal().generic_string() : c.generic_string();
			std::transform(key.begin(), key.end(), key.begin(), ::tolower);
			return key;
		}

		void invalidatePathMemo(const std::filesystem::path& path) const
		{
			if (!sessionActive) return;
			std::string key = CanonicalPathKey(path);
			std::lock_guard<std::mutex> lk(memoMutex);
			rawHashMemo.erase(key);
			shaderNodeMemo.erase(key);
		}

		inline static ShaderNode ReadShaderNodeFromDisk(const std::filesystem::path& path)
		{
			ShaderNode node{};
			std::ifstream f(path, std::ios::binary);
			if (!f.is_open()) return node;
			f.seekg(0, std::ios::end);
			const int64_t fileSize = static_cast<int64_t>(f.tellg());
			f.seekg(0, std::ios::beg);

			uint64_t h = MixBytes64(FNV1A_OFFSET, &fileSize, sizeof(fileSize));
			std::string content;
			if (fileSize > 0)
			{
				content.resize(static_cast<size_t>(fileSize));
				f.read(content.data(), static_cast<std::streamsize>(fileSize));
				h = MixBytes64(h, content.data(), content.size());
			}
			node.selfHash = h ? h : 1ULL;

			std::istringstream stream(content);
			std::string line;
			std::error_code ec;
			while (std::getline(stream, line))
			{
				size_t first = line.find_first_not_of(" \t");
				if (first == std::string::npos || line.compare(first, 8, "#include") != 0) continue;
				size_t q1 = line.find_first_of("\"<", first + 8);
				if (q1 == std::string::npos) continue;
				size_t q2 = line.find((line[q1] == '"') ? '"' : '>', q1 + 1);
				if (q2 == std::string::npos) continue;
				std::string incRel = line.substr(q1 + 1, q2 - q1 - 1);
				std::filesystem::path cand1 = path.parent_path() / incRel;
				std::filesystem::path cand2 = path.parent_path() / "Shared" / incRel;
				std::filesystem::path cand3(incRel);
				if (std::filesystem::exists(cand1, ec)) node.includes.push_back(cand1);
				else if (std::filesystem::exists(cand2, ec)) node.includes.push_back(cand2);
				else if (std::filesystem::exists(cand3, ec)) node.includes.push_back(cand3);
			}
			return node;
		}

		inline static void HashShaderFileRecursive(
			const std::filesystem::path& path,
			uint64_t& h,
			std::set<std::string>& visited,
			const CookCache* cache = nullptr)
		{
			std::string pathKey = CanonicalPathKey(path);
			if (!visited.insert(pathKey).second) return;

			ShaderNode node{};
			if (cache && cache->sessionActive)
			{
				{
					std::lock_guard<std::mutex> lk(cache->memoMutex);
					auto it = cache->shaderNodeMemo.find(pathKey);
					if (it != cache->shaderNodeMemo.end()) node = it->second;
				}
				if (node.selfHash == 0)
				{
					node = ReadShaderNodeFromDisk(path);
					if (node.selfHash != 0)
					{
						std::lock_guard<std::mutex> lk(cache->memoMutex);
						cache->shaderNodeMemo.emplace(pathKey, node);
					}
				}
			}
			else
			{
				node = ReadShaderNodeFromDisk(path);
			}
			if (node.selfHash == 0) return;

			h = CombineHashes(h, node.selfHash);
			for (const auto& incPath : node.includes)
			{
				HashShaderFileRecursive(incPath, h, visited, cache);
			}
		}

		inline static uint64_t ComputeShaderHashWithIncludes(const std::filesystem::path& hlslPath, const CookCache* cache = nullptr)
		{
			std::error_code ec;
			if (!std::filesystem::exists(hlslPath, ec)) return 0;
			uint64_t h = CombineHashes(FNV1A_OFFSET, static_cast<uint64_t>(kCookerVersion));
			std::set<std::string> visited;
			HashShaderFileRecursive(hlslPath, h, visited, cache);
			return h ? h : 1ULL;
		}

		inline static uint64_t ComputeRawFileHash(const std::filesystem::path& filePath, const CookCache* cache = nullptr)
		{
			std::error_code ec;
			if (!std::filesystem::exists(filePath, ec)) return 0;
			std::string key;
			if (cache && cache->sessionActive)
			{
				key = CanonicalPathKey(filePath);
				std::lock_guard<std::mutex> lk(cache->memoMutex);
				auto it = cache->rawHashMemo.find(key);
				if (it != cache->rawHashMemo.end()) return it->second;
			}

			std::ifstream f(filePath, std::ios::binary);
			if (!f.is_open()) return 0;
			f.seekg(0, std::ios::end);
			const int64_t fileSize = static_cast<int64_t>(f.tellg());
			f.seekg(0, std::ios::beg);

			uint64_t h = CombineHashes(FNV1A_OFFSET, static_cast<uint64_t>(kCookerVersion));
			h = MixBytes64(h, &fileSize, sizeof(fileSize));
			char buf[65536];
			while (f.read(buf, sizeof(buf)) || f.gcount() > 0)
			{
				h = MixBytes64(h, buf, static_cast<size_t>(f.gcount()));
			}
			if (h == 0) h = 1ULL;
			if (cache && cache->sessionActive)
			{
				std::lock_guard<std::mutex> lk(cache->memoMutex);
				cache->rawHashMemo[key] = h;
			}
			return h;
		}

		inline static uint64_t ComputeFileHash(const std::filesystem::path& filePath, const CookCache* cache = nullptr)
		{
			std::error_code ec;
			if (!std::filesystem::exists(filePath, ec)) return 0;
			std::string ext = filePath.extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
			if (ext == ".hlsl" || ext == ".hlsli")
			{
				return ComputeShaderHashWithIncludes(filePath, cache);
			}
			return ComputeRawFileHash(filePath, cache);
		}

		inline bool load(const std::filesystem::path& cachePath)
		{
			hashes.clear();
			std::error_code ec;
			if (!std::filesystem::exists(cachePath, ec)) return false;
			std::ifstream f(cachePath);
			if (!f.is_open()) return false;
			std::string line;
			while (std::getline(f, line))
			{
				if (line.empty()) continue;
				size_t sp = line.rfind(' ');
				if (sp == std::string::npos || sp == 0 || sp + 1 >= line.size()) continue;
				std::string key = line.substr(0, sp);
				uint64_t h = std::strtoull(line.c_str() + sp + 1, nullptr, 10);
				if (h != 0) hashes[key] = h;
			}
			return true;
		}

		inline bool save(const std::filesystem::path& cachePath) const
		{
			std::error_code ec;
			std::filesystem::create_directories(cachePath.parent_path(), ec);
			std::filesystem::path tmpPath = cachePath.string() + ".tmp";
			{
				std::ofstream f(tmpPath, std::ios::trunc);
				if (!f.is_open()) return false;
				for (const auto& [k, h] : hashes) f << k << " " << h << "\n";
				f.flush();
			}
			std::filesystem::rename(tmpPath, cachePath, ec);
			if (ec)
			{
				std::filesystem::copy_file(tmpPath, cachePath, std::filesystem::copy_options::overwrite_existing, ec);
				std::error_code ecRem;
				std::filesystem::remove(tmpPath, ecRem);
				if (ec) return false;
			}
			return true;
		}

		inline bool isKeyUpToDate(const std::string& virtualKey, uint64_t expectedHash) const
		{
			if (forceRecook) return false;
			auto it = hashes.find(virtualKey);
			return (it != hashes.end()) && (it->second == expectedHash);
		}

		inline void setKeyHash(const std::string& virtualKey, uint64_t hash) { hashes[virtualKey] = hash; }

		inline bool isUpToDate(const std::filesystem::path& sourcePath, const std::string& virtualKey) const
		{
			if (forceRecook) return false;
			auto it = hashes.find(virtualKey);
			return (it != hashes.end()) && (it->second == ComputeFileHash(sourcePath, this));
		}

		inline void update(const std::filesystem::path& sourcePath, const std::string& virtualKey)
		{
			invalidatePathMemo(sourcePath);
			hashes[virtualKey] = ComputeFileHash(sourcePath, this);
		}

		inline bool isShaderUpToDate(const std::filesystem::path& hlslPath, const std::string& virtualKey) const
		{
			if (forceRecook) return false;
			auto it = hashes.find(virtualKey);
			return (it != hashes.end()) && (it->second == ComputeShaderHashWithIncludes(hlslPath, this));
		}

		inline void updateShader(const std::filesystem::path& hlslPath, const std::string& virtualKey)
		{
			invalidatePathMemo(hlslPath);
			hashes[virtualKey] = ComputeShaderHashWithIncludes(hlslPath, this);
		}

		inline void pruneDeletedOutputs(const std::filesystem::path& sourceRoot, const std::filesystem::path& cookedRoot)
		{
			if (!std::filesystem::exists(cookedRoot) || !std::filesystem::exists(sourceRoot)) return;
			std::error_code ec;
			for (const auto& entry : std::filesystem::recursive_directory_iterator(cookedRoot, ec))
			{
				if (ec) break;
				if (!entry.is_regular_file()) continue;
				std::string ext = entry.path().extension().string();
				std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
				if (ext != ".dds" && ext != ".dfmesh") continue;
				auto rel = std::filesystem::relative(entry.path(), cookedRoot, ec);
				if (ec) continue;
				auto sourceParent = sourceRoot / rel.parent_path();
				std::string stem = entry.path().stem().string();

				bool foundSource = false;
				if (ext == ".dds")
				{
					static const char* kExts[] = { ".png", ".jpg", ".jpeg", ".bmp", ".hdr", ".dds", ".tga" };
					for (const char* e : kExts)
					{
						if (std::filesystem::exists(sourceParent / (stem + e), ec)) { foundSource = true; break; }
					}
					if (!foundSource && stem.size() > 4)
					{
						std::string stemLower = stem;
						std::transform(stemLower.begin(), stemLower.end(), stemLower.begin(), ::tolower);
						if (stemLower.ends_with("_orm"))
						{
							std::string prefix = stem.substr(0, stem.size() - 4);
							for (const char* e : kExts)
							{
								if (std::filesystem::exists(sourceParent / (prefix + "_roughness" + e), ec) ||
									std::filesystem::exists(sourceParent / (prefix + "_Roughness" + e), ec))
								{
									foundSource = true;
									break;
								}
							}
						}
						else if (stemLower.ends_with("_irradiance"))
						{
							std::string prefix = stem.substr(0, stem.size() - 11);
							if (std::filesystem::exists(sourceParent / (prefix + ".hdr"), ec)) foundSource = true;
						}
					}
				}
				else if (ext == ".dfmesh")
				{
					static const char* kMeshExts[] = { ".dfmesh", ".obj", ".fbx", ".gltf", ".glb" };
					for (const char* e : kMeshExts)
					{
						if (std::filesystem::exists(sourceParent / (stem + e), ec)) { foundSource = true; break; }
					}
				}
				if (!foundSource) std::filesystem::remove(entry.path(), ec);
			}
		}
	};

	inline std::vector<uint8_t> ReadDiskFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		if (!file.is_open()) return {};
		auto sz = file.tellg();
		file.seekg(0, std::ios::beg);
		std::vector<uint8_t> buf(static_cast<size_t>(sz));
		if (sz > 0) file.read(reinterpret_cast<char*>(buf.data()), sz);
		return buf;
	}

	inline void PrehashFilesParallel(const std::vector<std::filesystem::path>& paths, const CookCache* cache)
	{
		if (!cache || !cache->sessionActive || paths.size() < 4) return;
		std::vector<std::filesystem::path> unique;
		std::unordered_set<std::string> seen;
		unique.reserve(paths.size());
		for (const auto& p : paths)
		{
			std::string key = CookCache::CanonicalPathKey(p);
			if (seen.insert(key).second)
			{
				std::lock_guard<std::mutex> lk(cache->memoMutex);
				if (cache->rawHashMemo.find(key) == cache->rawHashMemo.end()) unique.push_back(p);
			}
		}
		if (unique.size() < 2) return;
		const size_t workersCount = std::min<size_t>(unique.size(), std::max(1u, std::thread::hardware_concurrency()));
		std::atomic<size_t> nextIdx{ 0 };
		std::vector<std::thread> workers;
		workers.reserve(workersCount);
		for (size_t t = 0; t < workersCount; ++t)
		{
			workers.emplace_back([&]() {
				for (;;)
				{
					const size_t idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
					if (idx >= unique.size()) break;
					CookCache::ComputeRawFileHash(unique[idx], cache);
				}
			});
		}
		for (auto& w : workers) if (w.joinable()) w.join();
	}

	bool CookShaders(const std::filesystem::path& shadersInDir, const std::filesystem::path& shadersOutDir, CookCache* cache = nullptr);
	bool CookTextures(const std::filesystem::path& inDir, const std::filesystem::path& outDir, CookCache* cache = nullptr);
	bool CookLightingIBL(const std::filesystem::path& outBakedDir, BakeQuality quality = BakeQuality::Production, CookCache* cache = nullptr);
	bool ConvolveProbeHDR(const std::filesystem::path& inHdrPath, const std::filesystem::path& outDdsPath, BakeQuality quality = BakeQuality::Production);
	bool CookMeshes(const std::filesystem::path& inDir, const std::filesystem::path& outDir, CookCache* cache = nullptr);
	void WriteManifest(const std::filesystem::path& manifestPath, const std::vector<CookedAsset>& assets);
}
