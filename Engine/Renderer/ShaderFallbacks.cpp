#include "ShaderLibrary.h"
#include "ShaderInternal.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Runtime/EngineContext.h"

#include <chrono>
#include <cstdio>
#include <d3dcompiler.h>
#include <fstream>
#include <filesystem>
#include <process.h>
#include <string_view>

namespace Core::Renderer
{
	namespace
	{
		bool findShaderSourceRoot(const std::string& shaderDir, std::filesystem::path& outRoot)
		{
			std::error_code ec;
			const std::filesystem::path candidates[] = {
				std::filesystem::path(shaderDir),
				std::filesystem::path("Engine/Shaders"),
				std::filesystem::path("../../../Engine/Shaders")
			};
			for (const auto& cand : candidates)
			{
				if (std::filesystem::exists(cand / "Common.hlsli", ec))
				{
					outRoot = cand;
					return true;
				}
			}
			return false;
		}

		// Check shared shader headers (.hlsli/.h) plus this specific shader source so editing
		// one unrelated .hlsl file does not force all cached .cso shaders to recompile.
		bool getLatestShaderDepTimestamp(
			const std::string& shaderDir,
			const std::string& shaderName,
			std::filesystem::file_time_type& outLatest)
		{
			std::filesystem::path root;
			if (!findShaderSourceRoot(shaderDir, root))
			{
				return false;
			}

			std::error_code ec;
			bool anyFound = false;
			auto recordTime = [&](const std::filesystem::path& p) {
				auto t = std::filesystem::last_write_time(p, ec);
				if (!ec && (!anyFound || t > outLatest))
				{
					outLatest = t;
					anyFound = true;
				}
			};

			const std::filesystem::path targetShader = root / std::filesystem::path(shaderName).filename();
			if (std::filesystem::exists(targetShader, ec))
			{
				recordTime(targetShader);
			}

			for (const auto& entry : std::filesystem::recursive_directory_iterator(root, ec))
			{
				if (!entry.is_regular_file(ec))
				{
					continue;
				}
				const std::string ext = entry.path().extension().string();
				if (ext == ".hlsli" || ext == ".h")
				{
					recordTime(entry.path());
				}
			}
			return anyFound;
		}

		// On-disk cache for runtime-compiled bytecode. Without it, every ShaderLibrary instance (each test, each
		// process launch) recompiles every shader that has no fresh cooked .cso, which made a fresh clone's test
		// run take ~30 minutes instead of under one.
		constexpr uint64_t kFnvOffset = 14695981039346656037ULL;
		constexpr uint64_t kFnvPrime = 1099511628211ULL;
		constexpr std::string_view kShaderCacheVersion = "df-shader-cache-v1";

		void hashBytes(uint64_t& hash, std::string_view bytes)
		{
			for (const char c : bytes)
			{
				hash ^= static_cast<uint8_t>(c);
				hash *= kFnvPrime;
			}
			hash ^= 0xFFu; // field separator so ("ab","c") and ("a","bc") differ
			hash *= kFnvPrime;
		}

		std::filesystem::path shaderCacheDirectory()
		{
			std::error_code ec;
			const std::filesystem::path tempDir = std::filesystem::temp_directory_path(ec);
			if (ec)
			{
				return {};
			}
			return tempDir / "DarkFire" / "ShaderCache";
		}

		// Expands #includes and defines so the cache key changes whenever any included file changes.
		bool preprocessShader(
			const std::string& source,
			const std::string& sourceName,
			const D3D_SHADER_MACRO* defines,
			std::string& outPreprocessed)
		{
			ID3DBlob* codeBlob = nullptr;
			ID3DBlob* errorBlob = nullptr;
			const HRESULT hr = D3DPreprocess(
				source.data(), source.size(), sourceName.c_str(), defines,
				D3D_COMPILE_STANDARD_FILE_INCLUDE, &codeBlob, &errorBlob);
			if (errorBlob)
			{
				errorBlob->Release();
			}
			if (FAILED(hr) || !codeBlob)
			{
				if (codeBlob)
				{
					codeBlob->Release();
				}
				return false;
			}
			outPreprocessed.assign(static_cast<const char*>(codeBlob->GetBufferPointer()), codeBlob->GetBufferSize());
			codeBlob->Release();
			return true;
		}

		bool readCachedBytecode(const std::filesystem::path& path, std::vector<uint8_t>& outBytecode)
		{
			std::ifstream file(path, std::ios::binary | std::ios::ate);
			if (!file.is_open())
			{
				return false;
			}
			const std::streamoff size = file.tellg();
			if (size <= 0)
			{
				return false;
			}
			outBytecode.resize(static_cast<size_t>(size));
			file.seekg(0, std::ios::beg);
			file.read(reinterpret_cast<char*>(outBytecode.data()), size);
			return file.good();
		}

		void writeCachedBytecode(const std::filesystem::path& path, const std::vector<uint8_t>& bytecode)
		{
			std::error_code ec;
			std::filesystem::create_directories(path.parent_path(), ec);
			if (ec)
			{
				return;
			}
			// Write to a unique temp file, then rename, so concurrent processes never read a partial file.
			const std::filesystem::path tempPath =
				path.string() + "." + std::to_string(_getpid()) + ".tmp";
			{
				std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
				if (!file.is_open())
				{
					return;
				}
				file.write(reinterpret_cast<const char*>(bytecode.data()), static_cast<std::streamsize>(bytecode.size()));
				if (!file.good())
				{
					file.close();
					std::filesystem::remove(tempPath, ec);
					return;
				}
			}
			std::filesystem::rename(tempPath, path, ec);
			if (ec)
			{
				std::filesystem::remove(tempPath, ec);
			}
		}
	}

	std::filesystem::path resolveShaderFilePath(const std::string& shaderDir, const std::string& shaderName)
	{
		std::filesystem::path filePath = std::filesystem::path(shaderDir) / shaderName;
		if (!std::filesystem::exists(filePath))
		{
			if (std::filesystem::exists("Engine/Shaders/" + shaderName)) filePath = "Engine/Shaders/" + shaderName;
			else if (std::filesystem::exists("../../../Engine/Shaders/" + shaderName)) filePath = "../../../Engine/Shaders/" + shaderName;
		}
		return filePath;
	}

	std::vector<uint8_t> tryLoadPrecompiledCSO(const std::string& shaderDir, const std::string& shaderName)
	{
		const std::string baseStem = std::filesystem::path(shaderName).stem().string();
		std::vector<uint8_t> precompiledBytecode;

		// 1. Packaged runtime fast path: prefer precompiled CSOs inside mounted Engine.pak VFS
		//    so packaged games never crawl ../../../Engine/Shaders and recompile at runtime.
		{
			auto& vfs = Core::EngineContext::Get().vfs;
			auto vfsRes = vfs.readBinaryFile("/Shaders/" + baseStem + ".cso");
			if (vfsRes.isOk() && !vfsRes.value().empty())
			{
				return std::move(vfsRes.value());
			}
			auto vfsRes2 = vfs.readBinaryFile("/engine/Shaders/" + baseStem + ".cso");
			if (vfsRes2.isOk() && !vfsRes2.value().empty())
			{
				return std::move(vfsRes2.value());
			}
		}

		std::filesystem::file_time_type latestDepTime{};
		const bool hasSourceTree = getLatestShaderDepTimestamp(shaderDir, shaderName, latestDepTime);

		std::error_code ec;
		const std::filesystem::path csoCandidates[] = {
			std::filesystem::path("Build/Engine/Cooked/Shaders") / (baseStem + ".cso"),
			std::filesystem::path("Build/Cooked/Shaders") / (baseStem + ".cso"),
			std::filesystem::path("Cooked/Shaders") / (baseStem + ".cso"),
			std::filesystem::path(shaderDir) / (baseStem + ".cso"),
			std::filesystem::path("../../../Build/Engine/Cooked/Shaders") / (baseStem + ".cso")
		};

		std::filesystem::path csoPath;
		for (const auto& cand : csoCandidates)
		{
			if (std::filesystem::exists(cand, ec))
			{
				csoPath = cand;
				break;
			}
		}

		if (!csoPath.empty())
		{
			bool csoIsFresh = true;
			if (hasSourceTree)
			{
				auto csoTime = std::filesystem::last_write_time(csoPath, ec);
				if (ec || csoTime < latestDepTime)
				{
					csoIsFresh = false;
				}
			}

			if (csoIsFresh)
			{
				std::ifstream csoFile(csoPath, std::ios::binary | std::ios::ate);
				if (csoFile.is_open())
				{
					auto sz = csoFile.tellg();
					csoFile.seekg(0, std::ios::beg);
					precompiledBytecode.resize(static_cast<size_t>(sz));
					csoFile.read(reinterpret_cast<char*>(precompiledBytecode.data()), sz);
				}
			}
		}

		return precompiledBytecode;
	}

	ShaderLibrary::ShaderLibrary(RHI::IRHIDevice& device, std::string shaderDir)
		: m_device(device)
		, m_shaderDir(std::move(shaderDir))
	{
		initializeFallbackShaders();
	}

	void ShaderLibrary::initializeFallbackShaders()
	{
		auto compileRes = compileSource(
			g_FallbackMagentaShaderHLSL,
			"EmbeddedFallbackMagenta.hlsl",
			"main",
			"ps_5_0");

		if (compileRes)
		{
			auto psRes = m_device.createPixelShader(*compileRes);
			if (psRes)
			{
				m_fallbackPixelShader = *psRes;
			}
		}
		else
		{
			const uint8_t dummyBytecode[] = { 0xDE, 0xAD, 0xBE, 0xEF };
			auto psRes = m_device.createPixelShader(dummyBytecode);
			if (psRes)
			{
				m_fallbackPixelShader = *psRes;
			}
		}
	}

	std::string ShaderLibrary::buildKey(
		const std::string& name,
		const std::string& entry,
		const std::vector<std::string>& keywords)
	{
		std::string key = name + "@" + entry;
		for (const auto& kw : keywords)
		{
			key += "+" + kw;
		}
		return key;
	}

	Result<std::vector<uint8_t>, std::string> ShaderLibrary::compileSource(
		const std::string& source,
		const std::string& sourceName,
		const std::string& entryPoint,
		const std::string& profile,
		const std::vector<std::string>& keywords)
	{
		std::vector<D3D_SHADER_MACRO> defines;
		for (const auto& kw : keywords)
		{
			defines.push_back({ kw.c_str(), "1" });
		}
		defines.push_back({ nullptr, nullptr });

		UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_PACK_MATRIX_ROW_MAJOR;
#if defined(DF_DEBUG)
		flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
		flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

		std::filesystem::path cachePath;
		const std::filesystem::path cacheDir = shaderCacheDirectory();
		std::string preprocessed;
		if (!cacheDir.empty() && preprocessShader(source, sourceName, defines.data(), preprocessed))
		{
			uint64_t hash = kFnvOffset;
			hashBytes(hash, kShaderCacheVersion);
			hashBytes(hash, std::to_string(D3D_COMPILER_VERSION));
			hashBytes(hash, profile);
			hashBytes(hash, entryPoint);
			hashBytes(hash, std::to_string(flags));
			hashBytes(hash, preprocessed);

			char hashText[17] = {};
			std::snprintf(hashText, sizeof(hashText), "%016llx", static_cast<unsigned long long>(hash));
			cachePath = cacheDir / (std::string(hashText) + ".dxbc");

			std::vector<uint8_t> cached;
			if (readCachedBytecode(cachePath, cached))
			{
				return Result<std::vector<uint8_t>, std::string>::ok(std::move(cached));
			}
		}

		ID3DBlob* codeBlob = nullptr;
		ID3DBlob* errorBlob = nullptr;

		const HRESULT hr = D3DCompile(
			source.data(),
			source.size(),
			sourceName.c_str(),
			defines.data(),
			D3D_COMPILE_STANDARD_FILE_INCLUDE,
			entryPoint.c_str(),
			profile.c_str(),
			flags,
			0,
			&codeBlob,
			&errorBlob);

		if (FAILED(hr))
		{
			std::string errorMsg;
			if (errorBlob)
			{
				errorMsg = static_cast<const char*>(errorBlob->GetBufferPointer());
				errorBlob->Release();
			}
			else
			{
				errorMsg = "Unknown compilation error (HRESULT: " + std::to_string(hr) + ")";
			}
			if (codeBlob)
			{
				codeBlob->Release();
			}
			return Result<std::vector<uint8_t>, std::string>::error(errorMsg);
		}

		if (errorBlob)
		{
			errorBlob->Release();
		}

		std::vector<uint8_t> bytecode(
			static_cast<const uint8_t*>(codeBlob->GetBufferPointer()),
			static_cast<const uint8_t*>(codeBlob->GetBufferPointer()) + codeBlob->GetBufferSize());
		codeBlob->Release();

		if (!cachePath.empty())
		{
			writeCachedBytecode(cachePath, bytecode);
		}
		return Result<std::vector<uint8_t>, std::string>::ok(std::move(bytecode));
	}
}
