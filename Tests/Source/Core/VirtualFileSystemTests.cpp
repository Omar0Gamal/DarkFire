#include "Engine/Core/VFS/VirtualFileSystem.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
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

	// A scratch directory that is removed again when the test ends.
	class ScratchDir
	{
	public:
		explicit ScratchDir(const char* name)
			: m_path(fs::temp_directory_path() / (std::string("darkfire_vfs_") + name))
		{
			fs::remove_all(m_path);
			fs::create_directories(m_path);
		}
		~ScratchDir()
		{
			std::error_code ec;
			fs::remove_all(m_path, ec);
		}
		ScratchDir(const ScratchDir&) = delete;
		ScratchDir& operator=(const ScratchDir&) = delete;

		const fs::path& path() const { return m_path; }

	private:
		fs::path m_path;
	};

	void writeFile(const fs::path& path, const std::string& text)
	{
		fs::create_directories(path.parent_path());
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out.write(text.data(), static_cast<std::streamsize>(text.size()));
	}

	std::vector<uint8_t> bytesOf(const std::string& text)
	{
		return {text.begin(), text.end()};
	}

	template<typename T>
	void appendPod(std::vector<uint8_t>& out, const T& value)
	{
		const auto* p = reinterpret_cast<const uint8_t*>(&value);
		out.insert(out.end(), p, p + sizeof(T));
	}

	template<typename T>
	void patchPod(std::vector<uint8_t>& out, size_t offset, const T& value)
	{
		std::memcpy(out.data() + offset, &value, sizeof(T));
	}

	// Builds a DFPK version 1 archive byte by byte, independently of the engine's writer, so the reader is
	// tested against the documented layout: header {magic, version, entryCount, tableOffset}, payloads, then
	// one {pathHash, dataOffset, dataSize, pathLength} record plus the path per entry.
	std::vector<uint8_t> buildPakV1(const std::vector<std::pair<std::string, std::string>>& files)
	{
		std::vector<uint8_t> out;
		out.insert(out.end(), {'D', 'F', 'P', 'K'});
		appendPod(out, uint32_t{1});
		appendPod(out, static_cast<uint32_t>(files.size()));
		appendPod(out, uint64_t{0}); // table offset, patched below

		std::vector<uint64_t> offsets;
		for (const auto& [path, data] : files)
		{
			offsets.push_back(out.size());
			out.insert(out.end(), data.begin(), data.end());
		}

		patchPod(out, 12, static_cast<uint64_t>(out.size()));
		for (size_t i = 0; i < files.size(); ++i)
		{
			const std::string& path = files[i].first;
			appendPod(out, df::VirtualFileSystem::hashPath(path));
			appendPod(out, offsets[i]);
			appendPod(out, static_cast<uint64_t>(files[i].second.size()));
			appendPod(out, static_cast<uint32_t>(path.size()));
			out.insert(out.end(), path.begin(), path.end());
		}
		return out;
	}

	void writeBytes(const fs::path& path, const std::vector<uint8_t>& bytes)
	{
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}

	// Offset of the first table record's dataSize field in an archive built by buildPakV1.
	size_t firstEntrySizeOffset(const std::vector<uint8_t>& pak)
	{
		uint64_t tableOffset = 0;
		std::memcpy(&tableOffset, pak.data() + 12, sizeof(tableOffset));
		return static_cast<size_t>(tableOffset) + 16;
	}
}

TEST_SUITE("Core: virtual file system")
{
	TEST_CASE("path hashing ignores case, slash direction and a missing leading slash")
	{
		const uint64_t h = df::VirtualFileSystem::hashPath("/Assets/Textures/Rock.png");
		CHECK(df::VirtualFileSystem::hashPath("/assets/textures/rock.png") == h);
		CHECK(df::VirtualFileSystem::hashPath("\\Assets\\Textures\\Rock.png") == h);
		CHECK(df::VirtualFileSystem::hashPath("Assets/Textures/Rock.png") == h);
		CHECK(df::VirtualFileSystem::hashPath("/Assets/Textures/Rock2.png") != h);

		CHECK(df::VirtualFileSystem::normalizeVirtualPath("a\\b\\c.txt") == "/a/b/c.txt");
		CHECK(df::VirtualFileSystem::normalizeVirtualPath("/a/b") == "/a/b");
	}

	TEST_CASE("the longest matching mount prefix wins")
	{
		ScratchDir dir("prefix");
		writeFile(dir.path() / "outer" / "b" / "file.txt", "outer");
		writeFile(dir.path() / "inner" / "file.txt", "inner");

		df::VirtualFileSystem vfs;
		vfs.mount("/a", dir.path() / "outer");
		vfs.mount("/a/b/", dir.path() / "inner");

		auto text = vfs.readTextFile("/a/b/file.txt");
		REQUIRE(text.isOk());
		CHECK(text.value() == "inner");

		vfs.unmount("/a/b");
		text = vfs.readTextFile("/a/b/file.txt");
		REQUIRE(text.isOk());
		CHECK(text.value() == "outer");

		// Backslashes and a missing leading slash resolve to the same file.
		auto same = vfs.readTextFile("a\\b\\file.txt");
		REQUIRE(same.isOk());
		CHECK(same.value() == "outer");
	}

	TEST_CASE("missing files and unmounted paths return errors")
	{
		ScratchDir dir("missing");
		df::VirtualFileSystem vfs;

		auto unmounted = vfs.readBinaryFile("/nowhere/file.bin");
		CHECK(unmounted.isErr());
		CHECK_FALSE(unmounted.error().empty());
		CHECK(vfs.resolve("/nowhere/file.bin").isErr());

		vfs.mount("/data", dir.path());
		CHECK_FALSE(vfs.exists("/data/absent.bin"));
		auto absent = vfs.readBinaryFile("/data/absent.bin");
		CHECK(absent.isErr());
		CHECK_FALSE(absent.error().empty());

		vfs.unmount("/data");
		writeFile(dir.path() / "present.txt", "x");
		CHECK_FALSE(vfs.exists("/data/present.txt"));
	}

	TEST_CASE("a PAK entry shadows a loose file at the same virtual path")
	{
		ScratchDir dir("shadow");
		writeFile(dir.path() / "loose" / "config.txt", "loose");
		writeBytes(dir.path() / "game.pak", buildPakV1({{"/config.txt", "packed"}}));

		df::VirtualFileSystem vfs;
		vfs.mount("/game", dir.path() / "loose");
		REQUIRE(vfs.mountPak("/game", dir.path() / "game.pak"));

		auto text = vfs.readTextFile("/game/config.txt");
		REQUIRE(text.isOk());
		CHECK(text.value() == "packed");

		vfs.unmountPak(dir.path() / "game.pak");
		text = vfs.readTextFile("/game/config.txt");
		REQUIRE(text.isOk());
		CHECK(text.value() == "loose");
	}

	TEST_CASE("a version 1 PAK reads back, including empty entries")
	{
		ScratchDir dir("v1");
		const std::string binary("\x00\x01\x02\xFF", 4);
		writeBytes(dir.path() / "v1.pak",
			buildPakV1({{"/Shaders/A.cso", "shader bytes"}, {"/Empty.txt", ""}, {"/Data/Raw.bin", binary}}));

		df::VirtualFileSystem vfs;
		REQUIRE(vfs.mountPak("/", dir.path() / "v1.pak"));

		auto a = vfs.readTextFile("/shaders/a.cso");
		REQUIRE(a.isOk());
		CHECK(a.value() == "shader bytes");

		CHECK(vfs.exists("/Empty.txt"));
		auto empty = vfs.readBinaryFile("/Empty.txt");
		REQUIRE(empty.isOk());
		CHECK(empty.value().empty());

		auto raw = vfs.readBinaryFile("/Data/Raw.bin");
		REQUIRE(raw.isOk());
		CHECK(raw.value() == bytesOf(binary));
	}

	TEST_CASE("PAKs written by createPakArchive read back")
	{
		ScratchDir dir("roundtrip");
		const fs::path pakPath = dir.path() / "roundtrip.pak";
		std::vector<std::pair<std::string, std::vector<uint8_t>>> files = {{"/Text/Hello.txt", bytesOf("hello world")},
			{"Models\\Mesh.bin", bytesOf(std::string(5000, 'm'))}};
		REQUIRE(df::VirtualFileSystem::createPakArchive(pakPath, files));

		df::VirtualFileSystem vfs;
		REQUIRE(vfs.mountPak("/pak", pakPath));
		auto hello = vfs.readBinaryFile("/pak/Text/Hello.txt");
		REQUIRE(hello.isOk());
		CHECK(hello.value() == files[0].second);
		auto mesh = vfs.readBinaryFile("/pak/Models/Mesh.bin");
		REQUIRE(mesh.isOk());
		CHECK(mesh.value() == files[1].second);
	}

	TEST_CASE("damaged PAKs are rejected instead of mounted")
	{
		ScratchDir dir("damaged");
		const std::vector<uint8_t> good = buildPakV1({{"/a.txt", "aaaa"}, {"/b.txt", "bbbb"}});
		df::VirtualFileSystem vfs;

		CHECK_FALSE(vfs.mountPak("/", dir.path() / "does_not_exist.pak"));

		std::vector<uint8_t> badMagic = good;
		badMagic[0] = 'X';
		writeBytes(dir.path() / "magic.pak", badMagic);
		CHECK_FALSE(vfs.mountPak("/", dir.path() / "magic.pak"));

		std::vector<uint8_t> badVersion = good;
		patchPod(badVersion, 4, uint32_t{99});
		writeBytes(dir.path() / "version.pak", badVersion);
		CHECK_FALSE(vfs.mountPak("/", dir.path() / "version.pak"));

		std::vector<uint8_t> truncated(good.begin(), good.end() - 6);
		writeBytes(dir.path() / "truncated.pak", truncated);
		CHECK_FALSE(vfs.mountPak("/", dir.path() / "truncated.pak"));

		std::vector<uint8_t> headerOnly(good.begin(), good.begin() + 10);
		writeBytes(dir.path() / "header.pak", headerOnly);
		CHECK_FALSE(vfs.mountPak("/", dir.path() / "header.pak"));

		CHECK_FALSE(vfs.exists("/a.txt"));
	}

	TEST_CASE("an entry that points past the end of the PAK fails to read")
	{
		ScratchDir dir("overrun");
		std::vector<uint8_t> pak = buildPakV1({{"/a.txt", "aaaa"}});
		patchPod(pak, firstEntrySizeOffset(pak), uint64_t{1} << 20);
		writeBytes(dir.path() / "overrun.pak", pak);

		df::VirtualFileSystem vfs;
		REQUIRE(vfs.mountPak("/", dir.path() / "overrun.pak"));
		auto read = vfs.readBinaryFile("/a.txt");
		CHECK(read.isErr());
		CHECK_FALSE(read.error().empty());
	}
}
