#include "ShaderLibrary.h"
#include "ShaderInternal.h"
#include "Engine/Runtime/EngineContext.h"
#include "Engine/Core/Log/Log.h"

#include <chrono>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Core::Renderer
{
	Result<std::shared_ptr<RHI::IVertexShader>, std::string> ShaderLibrary::getOrCreateVertexShader(
		const std::string& shaderName,
		const std::string& entryPoint,
		const std::vector<std::string>& keywords)
	{
		const std::string key = buildKey(shaderName, entryPoint, keywords);
		auto it = m_vertexShaders.find(key);
		if (it != m_vertexShaders.end())
		{
			return Result<std::shared_ptr<RHI::IVertexShader>, std::string>::ok(it->second);
		}

		std::vector<uint8_t> precompiledBytecode = keywords.empty() ? tryLoadPrecompiledCSO(m_shaderDir, shaderName) : std::vector<uint8_t>{};

		if (!precompiledBytecode.empty())
		{
			auto vsRes = m_device.createVertexShader(precompiledBytecode);
			if (vsRes)
			{
				m_vertexShaders[key] = *vsRes;
				m_bytecodeCache[key] = precompiledBytecode;
				return vsRes;
			}
		}

		std::filesystem::path filePath = resolveShaderFilePath(m_shaderDir, shaderName);
		std::ifstream file(filePath);
		if (!file.is_open())
		{
			m_lastError = "Shader file not found: " + filePath.string();
			DF_LOG_ERROR("Shader", "{}", m_lastError);
			return Result<std::shared_ptr<RHI::IVertexShader>, std::string>::error(m_lastError);
		}

		std::stringstream ss;
		ss << file.rdbuf();
		const std::string source = ss.str();

		auto compileRes = compileSource(source, filePath.string(), entryPoint, "vs_5_0", keywords);
		if (!compileRes)
		{
			m_lastError = compileRes.error();
			DF_LOG_ERROR("Shader", "Vertex Shader compilation error in {}: {}", shaderName, m_lastError);
			return Result<std::shared_ptr<RHI::IVertexShader>, std::string>::error(m_lastError);
		}

		auto vsRes = m_device.createVertexShader(*compileRes);
		if (!vsRes)
		{
			m_lastError = vsRes.error();
			DF_LOG_ERROR("Shader", "Failed to create Vertex Shader GPU resource for {}: {}", shaderName, m_lastError);
			return Result<std::shared_ptr<RHI::IVertexShader>, std::string>::error(m_lastError);
		}

		m_vertexShaders[key] = *vsRes;
		m_bytecodeCache[key] = *compileRes;
		return vsRes;
	}

	Result<std::shared_ptr<RHI::IPixelShader>, std::string> ShaderLibrary::getOrCreatePixelShader(
		const std::string& shaderName,
		const std::string& entryPoint,
		const std::vector<std::string>& keywords)
	{
		const std::string key = buildKey(shaderName, entryPoint, keywords);
		auto it = m_pixelShaders.find(key);
		if (it != m_pixelShaders.end())
		{
			return Result<std::shared_ptr<RHI::IPixelShader>, std::string>::ok(it->second);
		}

		std::vector<uint8_t> precompiledBytecode = keywords.empty() ? tryLoadPrecompiledCSO(m_shaderDir, shaderName) : std::vector<uint8_t>{};

		if (!precompiledBytecode.empty())
		{
			auto psRes = m_device.createPixelShader(precompiledBytecode);
			if (psRes)
			{
				m_pixelShaders[key] = *psRes;
				return psRes;
			}
		}

		std::filesystem::path filePath = resolveShaderFilePath(m_shaderDir, shaderName);
		std::ifstream file(filePath);
		if (!file.is_open())
		{
			m_lastError = "Shader file not found: " + filePath.string();
			DF_LOG_ERROR("Shader", "{}. Returning magenta fallback.", m_lastError);
			return Result<std::shared_ptr<RHI::IPixelShader>, std::string>::ok(m_fallbackPixelShader);
		}

		std::stringstream ss;
		ss << file.rdbuf();
		const std::string source = ss.str();

		auto compileRes = compileSource(source, filePath.string(), entryPoint, "ps_5_0", keywords);
		if (!compileRes)
		{
			m_lastError = compileRes.error();
			DF_LOG_ERROR("Shader", "Pixel Shader compilation error in {}: {}. Returning magenta fallback.", shaderName, m_lastError);
			return Result<std::shared_ptr<RHI::IPixelShader>, std::string>::ok(m_fallbackPixelShader);
		}

		auto psRes = m_device.createPixelShader(*compileRes);
		if (!psRes)
		{
			m_lastError = psRes.error();
			DF_LOG_ERROR("Shader", "Failed to create Pixel Shader GPU resource for {}: {}. Returning magenta fallback.", shaderName, m_lastError);
			return Result<std::shared_ptr<RHI::IPixelShader>, std::string>::ok(m_fallbackPixelShader);
		}

		m_pixelShaders[key] = *psRes;
		m_bytecodeCache[key] = *compileRes;
		return psRes;
	}

	Result<std::shared_ptr<RHI::IHullShader>, std::string> ShaderLibrary::getOrCreateHullShader(
		const std::string& shaderName,
		const std::string& entryPoint,
		const std::vector<std::string>& keywords)
	{
		const std::string key = buildKey(shaderName, entryPoint, keywords);
		auto it = m_hullShaders.find(key);
		if (it != m_hullShaders.end())
		{
			return Result<std::shared_ptr<RHI::IHullShader>, std::string>::ok(it->second);
		}

		std::vector<uint8_t> precompiledBytecode = keywords.empty() ? tryLoadPrecompiledCSO(m_shaderDir, shaderName) : std::vector<uint8_t>{};

		if (!precompiledBytecode.empty())
		{
			auto hsRes = m_device.createHullShader(precompiledBytecode);
			if (hsRes)
			{
				m_hullShaders[key] = *hsRes;
				return hsRes;
			}
		}

		std::filesystem::path filePath = resolveShaderFilePath(m_shaderDir, shaderName);
		std::ifstream file(filePath);
		if (!file.is_open())
		{
			m_lastError = "Shader file not found: " + filePath.string();
			return Result<std::shared_ptr<RHI::IHullShader>, std::string>::error(m_lastError);
		}
		std::stringstream ss;
		ss << file.rdbuf();
		auto compileRes = compileSource(ss.str(), filePath.string(), entryPoint, "hs_5_0", keywords);
		if (!compileRes)
		{
			m_lastError = compileRes.error();
			return Result<std::shared_ptr<RHI::IHullShader>, std::string>::error(m_lastError);
		}
		auto hsRes = m_device.createHullShader(*compileRes);
		if (!hsRes)
		{
			m_lastError = hsRes.error();
			return Result<std::shared_ptr<RHI::IHullShader>, std::string>::error(m_lastError);
		}
		m_hullShaders[key] = *hsRes;
		m_bytecodeCache[key] = *compileRes;
		return hsRes;
	}

	Result<std::shared_ptr<RHI::IDomainShader>, std::string> ShaderLibrary::getOrCreateDomainShader(
		const std::string& shaderName,
		const std::string& entryPoint,
		const std::vector<std::string>& keywords)
	{
		const std::string key = buildKey(shaderName, entryPoint, keywords);
		auto it = m_domainShaders.find(key);
		if (it != m_domainShaders.end())
		{
			return Result<std::shared_ptr<RHI::IDomainShader>, std::string>::ok(it->second);
		}

		std::vector<uint8_t> precompiledBytecode = keywords.empty() ? tryLoadPrecompiledCSO(m_shaderDir, shaderName) : std::vector<uint8_t>{};

		if (!precompiledBytecode.empty())
		{
			auto dsRes = m_device.createDomainShader(precompiledBytecode);
			if (dsRes)
			{
				m_domainShaders[key] = *dsRes;
				return dsRes;
			}
		}

		std::filesystem::path filePath = resolveShaderFilePath(m_shaderDir, shaderName);
		std::ifstream file(filePath);
		if (!file.is_open())
		{
			m_lastError = "Shader file not found: " + filePath.string();
			return Result<std::shared_ptr<RHI::IDomainShader>, std::string>::error(m_lastError);
		}
		std::stringstream ss;
		ss << file.rdbuf();
		auto compileRes = compileSource(ss.str(), filePath.string(), entryPoint, "ds_5_0", keywords);
		if (!compileRes)
		{
			m_lastError = compileRes.error();
			return Result<std::shared_ptr<RHI::IDomainShader>, std::string>::error(m_lastError);
		}
		auto dsRes = m_device.createDomainShader(*compileRes);
		if (!dsRes)
		{
			m_lastError = dsRes.error();
			return Result<std::shared_ptr<RHI::IDomainShader>, std::string>::error(m_lastError);
		}
		m_domainShaders[key] = *dsRes;
		m_bytecodeCache[key] = *compileRes;
		return dsRes;
	}

	Result<std::shared_ptr<RHI::IComputeShader>, std::string> ShaderLibrary::loadComputeShader(
		const std::string& name,
		const std::filesystem::path& path,
		const std::string& entryPoint)
	{
		auto it = m_computeShaders.find(name);
		if (it != m_computeShaders.end())
		{
			return Result<std::shared_ptr<RHI::IComputeShader>, std::string>::ok(it->second);
		}

		std::vector<uint8_t> precompiledBytecode = tryLoadPrecompiledCSO(m_shaderDir, path.string());

		if (!precompiledBytecode.empty())
		{
			auto csRes = m_device.createComputeShader(precompiledBytecode);
			if (csRes)
			{
				m_computeShaders[name] = *csRes;
				m_bytecodeCache[name] = precompiledBytecode;
				return csRes;
			}
		}

		std::filesystem::path filePath = path;
		if (!std::filesystem::exists(filePath))
		{
			filePath = std::filesystem::path(m_shaderDir) / path;
			if (!std::filesystem::exists(filePath))
			{
				if (std::filesystem::exists("Engine/Shaders/" + path.string()))
				{
					filePath = "Engine/Shaders/" + path.string();
				}
				else if (std::filesystem::exists("../../../Engine/Shaders/" + path.string()))
				{
					filePath = "../../../Engine/Shaders/" + path.string();
				}
			}
		}

		std::ifstream file(filePath);
		if (!file.is_open())
		{
			m_lastError = "Compute shader file not found: " + path.string();
			DF_LOG_ERROR("Shader", "{}", m_lastError);
			return Result<std::shared_ptr<RHI::IComputeShader>, std::string>::error(m_lastError);
		}

		std::stringstream ss;
		ss << file.rdbuf();
		const std::string source = ss.str();

		auto compileRes = compileSource(source, filePath.string(), entryPoint, "cs_5_0");
		if (!compileRes)
		{
			m_lastError = compileRes.error();
			DF_LOG_ERROR("Shader", "Compute Shader compilation error in {}: {}", path.string(), m_lastError);
			return Result<std::shared_ptr<RHI::IComputeShader>, std::string>::error(m_lastError);
		}

		auto csRes = m_device.createComputeShader(*compileRes);
		if (!csRes)
		{
			m_lastError = csRes.error();
			DF_LOG_ERROR("Shader", "Failed to create Compute Shader GPU resource for {}: {}", path.string(), m_lastError);
			return Result<std::shared_ptr<RHI::IComputeShader>, std::string>::error(m_lastError);
		}

		m_computeShaders[name] = *csRes;
		m_bytecodeCache[name] = *compileRes;
		return csRes;
	}

	std::shared_ptr<RHI::IComputeShader> ShaderLibrary::getComputeShader(const std::string& name) const
	{
		auto it = m_computeShaders.find(name);
		if (it != m_computeShaders.end())
		{
			return it->second;
		}
		return nullptr;
	}

	Result<std::shared_ptr<RHI::IComputeShader>, std::string> ShaderLibrary::getOrCreateComputeShader(
		const std::string& shaderName,
		const std::string& entryPoint,
		const std::vector<std::string>& keywords)
	{
		const std::string key = buildKey(shaderName, entryPoint, keywords);
		auto it = m_computeShaders.find(key);
		if (it != m_computeShaders.end())
		{
			return Result<std::shared_ptr<RHI::IComputeShader>, std::string>::ok(it->second);
		}
		return loadComputeShader(key, shaderName, entryPoint);
	}

	void ShaderLibrary::reloadShaders()
	{
		DF_LOG_INFO("Shader", "ShaderLibrary: Reloading shaders...");
		m_vertexShaders.clear();
		m_pixelShaders.clear();
		m_hullShaders.clear();
		m_domainShaders.clear();
		m_computeShaders.clear();
		m_bytecodeCache.clear();
		m_permutationCache.clear();
	}
}
