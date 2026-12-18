#include "Engine/Core/VFS/VirtualFileSystem.h"
#include "Tools/dfcook/CookMeshes.h"
#include "Tools/dfcook/CookPak.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#ifdef _MSC_VER
#pragma warning(disable : 5285)
#endif
#include "doctest/doctest.h"

namespace
{
	namespace fs = std::filesystem;

	using Triangle = std::array<uint32_t, 3>;

	// Rotates a triangle so its smallest index comes first; the winding is kept.
	Triangle canonical(uint32_t a, uint32_t b, uint32_t c)
	{
		if (b < a && b <= c)
		{
			return {b, c, a};
		}
		if (c < a && c < b)
		{
			return {c, a, b};
		}
		return {a, b, c};
	}

	std::vector<Triangle> sortedTriangles(const std::vector<uint32_t>& indices)
	{
		std::vector<Triangle> tris;
		for (size_t i = 0; i + 2 < indices.size(); i += 3)
		{
			tris.push_back(canonical(indices[i], indices[i + 1], indices[i + 2]));
		}
		std::sort(tris.begin(), tris.end());
		return tris;
	}

	// An n x n grid of quads, two triangles each.
	std::vector<uint32_t> gridIndices(uint32_t n)
	{
		std::vector<uint32_t> indices;
		const uint32_t stride = n + 1;
		for (uint32_t y = 0; y < n; ++y)
		{
			for (uint32_t x = 0; x < n; ++x)
			{
				const uint32_t v = y * stride + x;
				indices.insert(indices.end(), {v, v + stride, v + 1, v + 1, v + stride, v + stride + 1});
			}
		}
		return indices;
	}
}

TEST_SUITE("Tools: dfcook")
{
	TEST_CASE("PAKs written by dfcook mount and read back in the engine")
	{
		const fs::path dir = fs::temp_directory_path() / "darkfire_cookpak";
		fs::remove_all(dir);
		const fs::path pakPath = dir / "Game.pak";

		std::vector<std::pair<std::string, std::vector<uint8_t>>> files = {{"/Assets/Scenes/Main.dfscene", {'{', '}'}},
			{"Assets\\Meshes\\Rock.dfmesh", std::vector<uint8_t>(4096, 0x5A)}, {"/Assets/Empty.bin", {}}};
		std::vector<df::cook::CookedAsset> manifest;
		REQUIRE(df::cook::writePakArchive(pakPath, files, manifest));

		// The manifest records the normalised path, size and the same hash the engine looks files up by.
		REQUIRE(manifest.size() == files.size());
		CHECK(manifest[1].virtualPath == "/Assets/Meshes/Rock.dfmesh");
		CHECK(manifest[1].size == 4096);
		for (const auto& asset : manifest)
		{
			CHECK(asset.hash == df::VirtualFileSystem::hashPath(asset.virtualPath));
		}

		// The repetitive mesh payload is stored compressed.
		CHECK(std::filesystem::file_size(pakPath) < 4096);

		{
			df::VirtualFileSystem vfs;
			REQUIRE(vfs.mountPak("/", pakPath));
			for (const auto& [path, data] : files)
			{
				CAPTURE(path);
				auto read = vfs.readBinaryFile(path);
				REQUIRE(read.isOk());
				CHECK(read.value() == data);
			}
		}
		fs::remove_all(dir);
	}

	TEST_CASE("vertex cache optimisation reorders triangles without changing them")
	{
		const std::vector<uint32_t> original = gridIndices(12);
		std::vector<uint32_t> optimized = original;
		df::cook::optimizeVertexCache(optimized, 13 * 13);

		CHECK(optimized.size() == original.size());
		CHECK(sortedTriangles(optimized) == sortedTriangles(original));
	}

	TEST_CASE("QEM simplification returns fewer triangles that use existing vertices")
	{
		constexpr uint32_t kGrid = 16;
		std::vector<float> positions;
		for (uint32_t y = 0; y <= kGrid; ++y)
		{
			for (uint32_t x = 0; x <= kGrid; ++x)
			{
				positions.insert(positions.end(), {static_cast<float>(x), 0.0f, static_cast<float>(y)});
			}
		}
		const std::vector<uint32_t> indices = gridIndices(kGrid);

		std::vector<uint32_t> simplified;
		REQUIRE(df::cook::simplifyMeshQEM(positions, indices, 0.5f, simplified));
		CHECK(simplified.size() % 3 == 0);
		CHECK_FALSE(simplified.empty());
		CHECK(simplified.size() < indices.size());

		const uint32_t vertexCount = static_cast<uint32_t>(positions.size() / 3);
		CHECK(std::all_of(simplified.begin(), simplified.end(), [vertexCount](uint32_t i) { return i < vertexCount; }));
	}
}
