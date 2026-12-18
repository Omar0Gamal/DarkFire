#pragma once

// On-disk layout of DFPK archives, shared by the engine's reader and writer and by dfcook's writers.
// Include it only from .cpp files: it pulls in zstd.h.
//
//   PakHeader                    magic "DFPK", version, entry count, offset of the entry table
//   payloads                     one blob per entry, stored as the entry's codec says
//   entry table                  one record per entry followed by its virtual path (pathLength bytes)
//
// Version 1 records are PakEntryV1 and every payload is stored as is. Version 2 records are PakEntryV2, which add the
// codec and the original size, so each payload can be zstd-compressed. Readers accept both versions.

#include <cstdint>
#include <cstring>
#include <vector>

#include <zstd.h>

namespace df
{
	inline constexpr uint32_t kPakVersion1 = 1;
	inline constexpr uint32_t kPakVersion2 = 2;
	inline constexpr uint32_t kPakCurrentVersion = kPakVersion2;

	// Limits a reader enforces before allocating, so a damaged table cannot request absurd buffers.
	inline constexpr uint32_t kPakMaxPathLength = 4096;
	inline constexpr uint64_t kPakMaxEntrySize = uint64_t{1} << 32;

	// zstd level used by the writers: about as small as level 19 for cooked assets, at a fraction of the cook time.
	inline constexpr int kPakZstdLevel = 9;

	enum class PakCodec : uint32_t
	{
		None = 0,
		Zstd = 1
	};

#pragma pack(push, 1)
	struct PakHeader
	{
		char magic[4];
		uint32_t version;
		uint32_t entryCount;
		uint64_t tableOffset;
	};

	struct PakEntryV1
	{
		uint64_t pathHash;
		uint64_t dataOffset;
		uint64_t dataSize;
		uint32_t pathLength;
	};

	struct PakEntryV2
	{
		uint64_t pathHash;
		uint64_t dataOffset;
		uint64_t storedSize;   // bytes in the archive
		uint64_t originalSize; // bytes after decoding
		uint32_t codec;        // PakCodec
		uint32_t pathLength;
	};
#pragma pack(pop)

	static_assert(sizeof(PakHeader) == 20);
	static_assert(sizeof(PakEntryV1) == 28);
	static_assert(sizeof(PakEntryV2) == 40);

	inline PakHeader makePakHeader(uint32_t entryCount, uint64_t tableOffset)
	{
		PakHeader header{};
		std::memcpy(header.magic, "DFPK", 4);
		header.version = kPakCurrentVersion;
		header.entryCount = entryCount;
		header.tableOffset = tableOffset;
		return header;
	}

	inline bool hasPakMagic(const PakHeader& header)
	{
		return std::memcmp(header.magic, "DFPK", 4) == 0;
	}

	// Encodes one payload for a version 2 archive. Compresses with zstd and keeps the result only when it saves at
	// least 1/16 of the size; otherwise (already-compressed textures, tiny files) the bytes are stored as is.
	inline PakCodec encodePakPayload(const uint8_t* data, size_t size, std::vector<uint8_t>& out)
	{
		constexpr size_t kMinCompressSize = 64;
		if (size >= kMinCompressSize)
		{
			out.resize(ZSTD_compressBound(size));
			const size_t written = ZSTD_compress(out.data(), out.size(), data, size, kPakZstdLevel);
			if (!ZSTD_isError(written) && written < size - size / 16)
			{
				out.resize(written);
				return PakCodec::Zstd;
			}
		}
		out.assign(data, data + size);
		return PakCodec::None;
	}

	// Decodes one payload. Returns false when the stored bytes do not decode to exactly originalSize bytes.
	inline bool decodePakPayload(PakCodec codec, const uint8_t* stored, size_t storedSize, uint64_t originalSize,
		std::vector<uint8_t>& out)
	{
		if (originalSize > kPakMaxEntrySize)
		{
			return false;
		}
		switch (codec)
		{
			case PakCodec::None:
				if (storedSize != originalSize)
				{
					return false;
				}
				out.assign(stored, stored + storedSize);
				return true;
			case PakCodec::Zstd:
			{
				out.resize(static_cast<size_t>(originalSize));
				const size_t produced = ZSTD_decompress(out.data(), out.size(), stored, storedSize);
				return !ZSTD_isError(produced) && produced == originalSize;
			}
		}
		return false;
	}
}
