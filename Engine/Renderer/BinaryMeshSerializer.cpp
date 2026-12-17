#include "MeshPrimitives.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace Core::Renderer
{
	namespace
	{
		struct BufferWriter
		{
			std::vector<uint8_t> buffer;

			template<typename T>
			void write(const T& val)
			{
				static_assert(std::is_trivially_copyable_v<T>);
				const uint8_t* ptr = reinterpret_cast<const uint8_t*>(&val);
				buffer.insert(buffer.end(), ptr, ptr + sizeof(T));
			}

			void writeBytes(const void* data, size_t size)
			{
				if (size > 0 && data)
				{
					const uint8_t* ptr = static_cast<const uint8_t*>(data);
					buffer.insert(buffer.end(), ptr, ptr + size);
				}
			}

			void writeString(const std::string& str)
			{
				uint32_t len = static_cast<uint32_t>(str.size());
				write(len);
				if (len > 0)
				{
					writeBytes(str.data(), len);
				}
			}

			void writeSubmesh(const Submesh& sub)
			{
				write(sub.startIndexLocation);
				write(sub.indexCount);
				write(sub.baseVertexLocation);
				write(sub.localBounds);
				uint8_t cutout = static_cast<uint8_t>(
					(sub.isAlphaCutout ? 1u : 0u) | (sub.isTwoSided ? 2u : 0u) | (sub.isCloth ? 4u : 0u));
				write(cutout);
				writeString(sub.name);
				writeString(sub.defaultMaterialPath);
			}
		};

		struct BufferReader
		{
			const uint8_t* data = nullptr;
			size_t size = 0;
			size_t offset = 0;

			[[nodiscard]] bool hasRemaining(size_t bytes) const noexcept { return offset + bytes <= size; }

			template<typename T>
			bool read(T& val)
			{
				static_assert(std::is_trivially_copyable_v<T>);
				if (!hasRemaining(sizeof(T)))
				{
					return false;
				}
				std::memcpy(&val, data + offset, sizeof(T));
				offset += sizeof(T);
				return true;
			}

			bool readBytes(void* dest, size_t bytes)
			{
				if (bytes == 0) return true;
				if (!hasRemaining(bytes)) return false;
				std::memcpy(dest, data + offset, bytes);
				offset += bytes;
				return true;
			}

			bool readString(std::string& str)
			{
				uint32_t len = 0;
				if (!read(len)) return false;
				if (len > 0)
				{
					if (!hasRemaining(len)) return false;
					str.assign(reinterpret_cast<const char*>(data + offset), len);
					offset += len;
				}
				else
				{
					str.clear();
				}
				return true;
			}

			bool readSubmesh(Submesh& sub)
			{
				if (!read(sub.startIndexLocation)) return false;
				if (!read(sub.indexCount)) return false;
				if (!read(sub.baseVertexLocation)) return false;
				if (!read(sub.localBounds)) return false;
				uint8_t cutout = 0;
				if (!read(cutout)) return false;
				sub.isAlphaCutout = (cutout & 1u) != 0u;
				sub.isTwoSided = (cutout & 2u) != 0u;
				sub.isCloth = (cutout & 4u) != 0u;
				if (!readString(sub.name)) return false;
				if (!readString(sub.defaultMaterialPath)) return false;
				return true;
			}
		};
	}

	bool SaveBinaryMesh(const std::filesystem::path& filePath, const MeshData& meshData)
	{
		BufferWriter writer;

		// Header
		constexpr uint32_t kDfMeshMagic = 0x534D4644; // 'DFMS'
		constexpr uint32_t kDfMeshVersion = 1;

		writer.write(kDfMeshMagic);
		writer.write(kDfMeshVersion);
		writer.write<uint32_t>(static_cast<uint32_t>(meshData.vertices.size()));
		writer.write<uint32_t>(static_cast<uint32_t>(meshData.indices.size()));
		writer.write<uint32_t>(static_cast<uint32_t>(meshData.submeshes.size()));
		writer.write<uint32_t>(static_cast<uint32_t>(meshData.lodLevels.size()));
		writer.write<Math::BoundingBox>(meshData.localBounds);
		writer.write<uint32_t>(meshData.shadowOpaqueStartIndex);
		writer.write<uint32_t>(meshData.shadowOpaqueIndexCount);

		// Contiguous vertices
		if (!meshData.vertices.empty())
		{
			writer.writeBytes(meshData.vertices.data(), meshData.vertices.size() * sizeof(VertexMesh));
		}

		// Contiguous indices
		if (!meshData.indices.empty())
		{
			writer.writeBytes(meshData.indices.data(), meshData.indices.size() * sizeof(uint32_t));
		}

		// Submesh table
		for (const auto& sub : meshData.submeshes)
		{
			writer.writeSubmesh(sub);
		}

		// LOD table
		for (const auto& lod : meshData.lodLevels)
		{
			writer.write(lod.startIndexLocation);
			writer.write(lod.indexCount);
			writer.write(lod.maxDistance);
			writer.write<uint32_t>(static_cast<uint32_t>(lod.submeshes.size()));
			for (const auto& sub : lod.submeshes)
			{
				writer.writeSubmesh(sub);
			}
		}

		if (filePath.has_parent_path())
		{
			std::error_code ec;
			std::filesystem::create_directories(filePath.parent_path(), ec);
		}

		std::ofstream out(filePath, std::ios::binary);
		if (!out.is_open())
		{
			return false;
		}

		out.write(reinterpret_cast<const char*>(writer.buffer.data()), writer.buffer.size());
		return out.good();
	}

	bool LoadBinaryMeshFromMemory(const uint8_t* data, size_t size, MeshData& outMeshData)
	{
		if (!data || size < 52)
		{
			return false;
		}

		BufferReader reader{data, size, 0};

		uint32_t magic = 0;
		uint32_t version = 0;
		uint32_t vertexCount = 0;
		uint32_t indexCount = 0;
		uint32_t submeshCount = 0;
		uint32_t lodCount = 0;
		Math::BoundingBox localBounds{};
		uint32_t shadowOpaqueStartIndex = 0;
		uint32_t shadowOpaqueIndexCount = 0;

		if (!reader.read(magic) || magic != 0x534D4644) return false;
		if (!reader.read(version) || version != 1) return false;
		if (!reader.read(vertexCount)) return false;
		if (!reader.read(indexCount)) return false;
		if (!reader.read(submeshCount)) return false;
		if (!reader.read(lodCount)) return false;
		if (!reader.read(localBounds)) return false;
		if (!reader.read(shadowOpaqueStartIndex)) return false;
		if (!reader.read(shadowOpaqueIndexCount)) return false;

		MeshData result{};
		result.localBounds = localBounds;
		result.shadowOpaqueStartIndex = shadowOpaqueStartIndex;
		result.shadowOpaqueIndexCount = shadowOpaqueIndexCount;

		// Contiguous vertices
		result.vertices.resize(vertexCount);
		if (vertexCount > 0)
		{
			if (!reader.readBytes(result.vertices.data(), vertexCount * sizeof(VertexMesh)))
			{
				return false;
			}
		}

		// Contiguous indices
		result.indices.resize(indexCount);
		if (indexCount > 0)
		{
			if (!reader.readBytes(result.indices.data(), indexCount * sizeof(uint32_t)))
			{
				return false;
			}
		}

		// Submesh table
		result.submeshes.resize(submeshCount);
		for (uint32_t i = 0; i < submeshCount; ++i)
		{
			if (!reader.readSubmesh(result.submeshes[i]))
			{
				return false;
			}
		}

		// LOD table
		result.lodLevels.resize(lodCount);
		for (uint32_t i = 0; i < lodCount; ++i)
		{
			auto& lod = result.lodLevels[i];
			if (!reader.read(lod.startIndexLocation)) return false;
			if (!reader.read(lod.indexCount)) return false;
			if (!reader.read(lod.maxDistance)) return false;
			uint32_t lodSubCount = 0;
			if (!reader.read(lodSubCount)) return false;
			lod.submeshes.resize(lodSubCount);
			for (uint32_t s = 0; s < lodSubCount; ++s)
			{
				if (!reader.readSubmesh(lod.submeshes[s]))
				{
					return false;
				}
			}
		}

		outMeshData = std::move(result);
		return true;
	}

	bool LoadBinaryMesh(const std::string& virtualOrDiskPath, MeshData& outMeshData)
	{
		// 1. Try unified VFS -> Physical fallback via AssetPathResolver
		auto binRes = Core::AssetPathResolver::readBinary(virtualOrDiskPath);
		if (binRes.isOk() && !binRes.value().empty())
		{
			return LoadBinaryMeshFromMemory(binRes.value().data(), binRes.value().size(), outMeshData);
		}

		// 2. Direct physical filesystem fallback
		std::filesystem::path p(virtualOrDiskPath);
		std::error_code ec;
		if (std::filesystem::exists(p, ec) && !std::filesystem::is_directory(p, ec))
		{
			std::ifstream file(p, std::ios::binary | std::ios::ate);
			if (file.is_open())
			{
				std::streamsize fileSize = file.tellg();
				if (fileSize > 0)
				{
					file.seekg(0, std::ios::beg);
					std::vector<uint8_t> buffer(static_cast<size_t>(fileSize));
					if (file.read(reinterpret_cast<char*>(buffer.data()), fileSize))
					{
						return LoadBinaryMeshFromMemory(buffer.data(), buffer.size(), outMeshData);
					}
				}
			}
		}

		return false;
	}

}
