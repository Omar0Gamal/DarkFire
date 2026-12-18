#include "Engine/Core/VFS/VirtualFileSystem.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/PakFormat.h"
#include <fstream>
#include <algorithm>
#include <cstring>

namespace df
{
	namespace
	{
		// Reads one entry-table record (and its path) in the layout of the given archive version.
		bool readPakEntry(std::ifstream& file, uint32_t version, PakEntry& out)
		{
			uint32_t pathLength = 0;
			if (version == kPakVersion1)
			{
				PakEntryV1 disk{};
				if (!file.read(reinterpret_cast<char*>(&disk), sizeof(disk)))
				{
					return false;
				}
				out.pathHash = disk.pathHash;
				out.offset = disk.dataOffset;
				out.size = disk.dataSize;
				out.originalSize = disk.dataSize;
				out.codec = static_cast<uint32_t>(PakCodec::None);
				pathLength = disk.pathLength;
			}
			else
			{
				PakEntryV2 disk{};
				if (!file.read(reinterpret_cast<char*>(&disk), sizeof(disk)))
				{
					return false;
				}
				if (disk.codec > static_cast<uint32_t>(PakCodec::Zstd) || disk.originalSize > kPakMaxEntrySize)
				{
					return false;
				}
				out.pathHash = disk.pathHash;
				out.offset = disk.dataOffset;
				out.size = disk.storedSize;
				out.originalSize = disk.originalSize;
				out.codec = disk.codec;
				pathLength = disk.pathLength;
			}

			if (pathLength > kPakMaxPathLength || out.size > kPakMaxEntrySize)
			{
				return false;
			}
			out.virtualPath.assign(pathLength, '\0');
			return static_cast<bool>(file.read(out.virtualPath.data(), pathLength));
		}
	}

	static constexpr uint64_t FNV1A_OFFSET = 14695981039346656037ULL;
	static constexpr uint64_t FNV1A_PRIME = 1099511628211ULL;

	uint64_t VirtualFileSystem::hashPath(std::string_view path) noexcept
	{
		uint64_t hash = FNV1A_OFFSET;
		if (path.empty())
		{
			return hash;
		}

		if (path.front() != '/' && path.front() != '\\')
		{
			hash ^= static_cast<uint64_t>(static_cast<uint8_t>('/'));
			hash *= FNV1A_PRIME;
		}

		for (char c : path)
		{
			char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : (c == '\\' ? '/' : c);
			hash ^= static_cast<uint64_t>(static_cast<uint8_t>(lower));
			hash *= FNV1A_PRIME;
		}
		return hash;
	}

	VirtualFileSystem::VirtualFileSystem() = default;

	std::string VirtualFileSystem::normalizeVirtualPath(std::string_view path)
	{
		std::string result(path);
		std::replace(result.begin(), result.end(), '\\', '/');
		if (!result.empty() && result.front() != '/')
		{
			result.insert(result.begin(), '/');
		}
		return result;
	}

	void VirtualFileSystem::mount(std::string_view virtualPrefix, const std::filesystem::path& physicalPath)
	{
		std::unique_lock lock(m_mutex);
		std::string prefix = normalizeVirtualPath(virtualPrefix);
		if (!prefix.empty() && prefix.back() != '/')
		{
			prefix += '/';
		}
		std::error_code ec;
		std::filesystem::path abs = std::filesystem::absolute(physicalPath.empty() ? "." : physicalPath, ec);
		m_mounts[prefix] = abs;
	}

	void VirtualFileSystem::unmount(std::string_view virtualPrefix)
	{
		std::unique_lock lock(m_mutex);
		std::string prefix = normalizeVirtualPath(virtualPrefix);
		if (!prefix.empty() && prefix.back() != '/')
		{
			prefix += '/';
		}
		m_mounts.erase(prefix);
	}

	bool VirtualFileSystem::mountPak(std::string_view virtualPrefix, const std::filesystem::path& pakPath)
	{
		std::unique_lock lock(m_mutex);

		std::ifstream file(pakPath, std::ios::binary);
		if (!file.is_open())
		{
			return false;
		}

		PakHeader header{};
		if (!file.read(reinterpret_cast<char*>(&header), sizeof(header)))
		{
			return false;
		}

		if (!hasPakMagic(header) || (header.version != kPakVersion1 && header.version != kPakVersion2))
		{
			return false;
		}

		file.seekg(header.tableOffset, std::ios::beg);
		if (!file.good())
		{
			return false;
		}

		PakArchive archive;
		std::error_code ec;
		archive.pakFilePath = std::filesystem::absolute(pakPath, ec);
		archive.mountPrefix = normalizeVirtualPath(virtualPrefix);
		if (!archive.mountPrefix.empty() && archive.mountPrefix.back() != '/')
		{
			archive.mountPrefix += '/';
		}

		for (uint32_t i = 0; i < header.entryCount; ++i)
		{
			PakEntry entry;
			if (!readPakEntry(file, header.version, entry))
			{
				return false;
			}
			const std::string& vpath = entry.virtualPath;

			archive.entries[entry.pathHash] = entry;

			// Also index with prefixed virtual path if prefix is set
			if (!archive.mountPrefix.empty() && archive.mountPrefix != "/")
			{
				std::string prefixed = archive.mountPrefix;
				if (!vpath.empty() && vpath.front() == '/')
				{
					prefixed += vpath.substr(1);
				}
				else
				{
					prefixed += vpath;
				}
				uint64_t prefixedHash = hashPath(prefixed);
				archive.entries[prefixedHash] = entry;
			}
		}

		m_pakArchives.push_back(std::move(archive));
		return true;
	}

	void VirtualFileSystem::unmountPak(const std::filesystem::path& pakPath)
	{
		std::unique_lock lock(m_mutex);
		auto absPath = std::filesystem::absolute(pakPath);
		m_pakArchives.erase(std::remove_if(m_pakArchives.begin(), m_pakArchives.end(),
								[&](const PakArchive& a) { return a.pakFilePath == absPath; }),
			m_pakArchives.end());
	}

	Result<std::filesystem::path> VirtualFileSystem::resolve(std::string_view virtualPath) const
	{
		std::shared_lock lock(m_mutex);
		std::string norm = normalizeVirtualPath(virtualPath);

		// Find best matching mount point (longest prefix match)
		const std::string* bestPrefix = nullptr;
		const std::filesystem::path* bestTarget = nullptr;

		for (const auto& [prefix, target] : m_mounts)
		{
			if (norm.rfind(prefix, 0) == 0) // starts_with
			{
				if (!bestPrefix || prefix.length() > bestPrefix->length())
				{
					bestPrefix = &prefix;
					bestTarget = &target;
				}
			}
		}

		if (!bestPrefix)
		{
			return Result<std::filesystem::path>::error("No mount point found for virtual path: " + norm);
		}

		std::string relativePath = norm.substr(bestPrefix->length());
		std::filesystem::path resolved = *bestTarget / relativePath;
		return Result<std::filesystem::path>::ok(resolved);
	}

	bool VirtualFileSystem::exists(std::string_view virtualPath) const
	{
		std::shared_lock lock(m_mutex);
		uint64_t hash = hashPath(virtualPath);

		for (const auto& archive : m_pakArchives)
		{
			if (archive.entries.find(hash) != archive.entries.end())
			{
				return true;
			}
		}

		// Fallback to disk
		std::string norm = normalizeVirtualPath(virtualPath);
		for (const auto& [prefix, target] : m_mounts)
		{
			if (norm.rfind(prefix, 0) == 0)
			{
				std::string relativePath = norm.substr(prefix.length());
				std::filesystem::path resolved = target / relativePath;
				if (std::filesystem::exists(resolved))
				{
					return true;
				}
			}
		}

		return false;
	}

	Result<std::vector<uint8_t>> VirtualFileSystem::readBinaryFile(std::string_view virtualPath) const
	{
		std::shared_lock lock(m_mutex);
		uint64_t hash = hashPath(virtualPath);

		// 1. Check mounted Pak archives first
		for (const auto& archive : m_pakArchives)
		{
			auto it = archive.entries.find(hash);
			if (it != archive.entries.end())
			{
				std::ifstream file(archive.pakFilePath, std::ios::binary);
				if (!file.is_open())
				{
					return Result<std::vector<uint8_t>>::error(
						"Failed to open pak file: " + archive.pakFilePath.string());
				}

				file.seekg(it->second.offset, std::ios::beg);
				if (!file.good())
				{
					return Result<std::vector<uint8_t>>::error(
						"Failed to seek to pak entry offset: " + it->second.virtualPath);
				}

				std::vector<uint8_t> stored(static_cast<size_t>(it->second.size));
				if (!file.read(reinterpret_cast<char*>(stored.data()), static_cast<std::streamsize>(stored.size())))
				{
					return Result<std::vector<uint8_t>>::error(
						"Failed to read pak entry data: " + it->second.virtualPath);
				}

				const auto codec = static_cast<PakCodec>(it->second.codec);
				if (codec == PakCodec::None && it->second.size == it->second.originalSize)
				{
					return Result<std::vector<uint8_t>>::ok(std::move(stored));
				}
				std::vector<uint8_t> decoded;
				if (!decodePakPayload(codec, stored.data(), stored.size(), it->second.originalSize, decoded))
				{
					return Result<std::vector<uint8_t>>::error(
						"Failed to decode pak entry data: " + it->second.virtualPath);
				}
				return Result<std::vector<uint8_t>>::ok(std::move(decoded));
			}
		}

		// 2. Check disk mounts
		std::string norm = normalizeVirtualPath(virtualPath);
		const std::string* bestPrefix = nullptr;
		const std::filesystem::path* bestTarget = nullptr;

		for (const auto& [prefix, target] : m_mounts)
		{
			if (norm.rfind(prefix, 0) == 0)
			{
				if (!bestPrefix || prefix.length() > bestPrefix->length())
				{
					bestPrefix = &prefix;
					bestTarget = &target;
				}
			}
		}

		if (!bestPrefix)
		{
			return Result<std::vector<uint8_t>>::error("No mount point or pak entry found for virtual path: " + norm);
		}

		std::string relativePath = norm.substr(bestPrefix->length());
		std::filesystem::path resolved = *bestTarget / relativePath;

		std::ifstream file(resolved, std::ios::binary | std::ios::ate);
		if (!file.is_open())
		{
			return Result<std::vector<uint8_t>>::error("Failed to open file: " + resolved.string());
		}

		std::streamsize size = file.tellg();
		file.seekg(0, std::ios::beg);

		std::vector<uint8_t> buffer(static_cast<size_t>(size));
		if (!file.read(reinterpret_cast<char*>(buffer.data()), size))
		{
			return Result<std::vector<uint8_t>>::error("Failed to read file: " + resolved.string());
		}

		return Result<std::vector<uint8_t>>::ok(std::move(buffer));
	}

	Result<std::string> VirtualFileSystem::readTextFile(std::string_view virtualPath) const
	{
		auto binaryRes = readBinaryFile(virtualPath);
		if (binaryRes.isErr())
		{
			return Result<std::string>::error(binaryRes.error());
		}

		const auto& bytes = binaryRes.value();
		return Result<std::string>::ok(std::string(bytes.begin(), bytes.end()));
	}

	bool VirtualFileSystem::createPakArchive(const std::filesystem::path& pakPath,
		const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files)
	{
		std::filesystem::create_directories(pakPath.parent_path());
		std::ofstream outFile(pakPath, std::ios::binary | std::ios::trunc);
		if (!outFile.is_open())
		{
			return false;
		}

		// Header first with a zero table offset; it is rewritten once the payloads are written.
		PakHeader header = makePakHeader(static_cast<uint32_t>(files.size()), 0);
		outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));

		std::vector<std::pair<PakEntryV2, std::string>> records;
		records.reserve(files.size());
		std::vector<uint8_t> encoded;

		for (const auto& [vpath, data] : files)
		{
			std::string norm = normalizeVirtualPath(vpath);
			PakEntryV2 record{};
			record.pathHash = hashPath(norm);
			record.dataOffset = static_cast<uint64_t>(outFile.tellp());
			record.originalSize = data.size();
			record.codec = static_cast<uint32_t>(encodePakPayload(data.data(), data.size(), encoded));
			record.storedSize = encoded.size();
			record.pathLength = static_cast<uint32_t>(norm.size());
			if (!encoded.empty())
			{
				outFile.write(reinterpret_cast<const char*>(encoded.data()),
					static_cast<std::streamsize>(encoded.size()));
			}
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
		return static_cast<bool>(outFile);
	}
}
