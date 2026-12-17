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

// Shared PAK structures, hashing and path helpers for dfcook.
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
}
