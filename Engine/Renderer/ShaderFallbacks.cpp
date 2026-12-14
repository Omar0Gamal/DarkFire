#include "ShaderLibrary.h"
#include "ShaderInternal.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Runtime/EngineContext.h"

#include <chrono>
#include <d3dcompiler.h>
#include <fstream>
#include <filesystem>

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

		return Result<std::vector<uint8_t>, std::string>::ok(std::move(bytecode));
	}
}
