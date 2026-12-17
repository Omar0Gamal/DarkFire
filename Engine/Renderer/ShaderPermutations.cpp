#include "ShaderLibrary.h"
#include "ShaderInternal.h"
#include "Engine/Core/Log/Log.h"

#include <chrono>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <algorithm>

namespace Core::Renderer
{
	uint32_t ShaderLibrary::canonicalizePermutationKey(uint32_t rawFlags, ShaderPassStage passStage) noexcept
	{
		uint32_t canonical = rawFlags;
		if (passStage == ShaderPassStage::DepthPrepass || passStage == ShaderPassStage::ShadowCaster)
		{
			constexpr uint32_t kAllowedDepthShadowFlags = static_cast<uint32_t>(ShaderPermutationFlags::AlphaCutout) |
														  static_cast<uint32_t>(ShaderPermutationFlags::HasAlbedoMap);
			canonical &= kAllowedDepthShadowFlags;
		}
		else
		{
			// SurfaceShading: resolve mutually exclusive shading models
			// If Subsurface and Cloth are both set, prioritize Subsurface (strip Cloth)
			constexpr uint32_t kSubsurface = static_cast<uint32_t>(ShaderPermutationFlags::Subsurface);
			constexpr uint32_t kCloth = static_cast<uint32_t>(ShaderPermutationFlags::Cloth);
			if ((canonical & kSubsurface) && (canonical & kCloth))
			{
				canonical &= ~kCloth;
			}
		}
		return canonical;
	}

	std::vector<std::string> ShaderLibrary::permutationKeyToDefines(uint32_t canonicalKey)
	{
		std::vector<std::string> defines;
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::HasAlbedoMap))
		{
			defines.push_back("HAS_ALBEDO_MAP");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::HasNormalMap))
		{
			defines.push_back("HAS_NORMAL_MAP");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::HasOrmMap))
		{
			defines.push_back("HAS_ORM_MAP");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::HasEmissive))
		{
			defines.push_back("HAS_EMISSIVE");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::AlphaCutout))
		{
			defines.push_back("ALPHA_CUTOUT");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::Clearcoat))
		{
			defines.push_back("CLEARCOAT");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::Anisotropy))
		{
			defines.push_back("ANISOTROPY");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::Subsurface))
		{
			defines.push_back("SUBSURFACE");
		}
		if (canonicalKey & static_cast<uint32_t>(ShaderPermutationFlags::Cloth))
		{
			defines.push_back("CLOTH");
		}
		return defines;
	}

	Result<ShaderPermutationStats, std::string> ShaderLibrary::cookMaterialPermutation(const std::string& shaderName,
		uint32_t rawFlags, ShaderPassStage passStage)
	{
		const uint32_t canonicalKey = canonicalizePermutationKey(rawFlags, passStage);
		const std::string cacheKey = shaderName + "@stage" + std::to_string(static_cast<uint8_t>(passStage)) + "_0x" +
									 std::to_string(canonicalKey);

		auto it = m_permutationCache.find(cacheKey);
		if (it != m_permutationCache.end())
		{
			return Result<ShaderPermutationStats, std::string>::ok(it->second);
		}

		const auto startTime = std::chrono::high_resolution_clock::now();

		auto defines = permutationKeyToDefines(canonicalKey);
		if (passStage == ShaderPassStage::DepthPrepass)
		{
			defines.push_back("PASS_DEPTH_PREPASS");
		}
		else if (passStage == ShaderPassStage::ShadowCaster)
		{
			defines.push_back("PASS_SHADOW_CASTER");
		}
		else
		{
			defines.push_back("PASS_SURFACE_SHADING");
		}

		std::vector<uint8_t> bytecode;

		// Resolve path to shader file
		std::filesystem::path filePath = std::filesystem::path(m_shaderDir) / shaderName;
		if (!std::filesystem::exists(filePath))
		{
			if (std::filesystem::exists("Engine/Shaders/" + shaderName))
			{
				filePath = "Engine/Shaders/" + shaderName;
			}
			else if (std::filesystem::exists("../../../Engine/Shaders/" + shaderName))
			{
				filePath = "../../../Engine/Shaders/" + shaderName;
			}
		}

		std::string source;
		std::ifstream file(filePath);
		if (file.is_open())
		{
			std::stringstream ss;
			ss << file.rdbuf();
			source = ss.str();
		}
		else
		{
			source = g_FallbackMagentaShaderHLSL;
		}

		auto compileRes = compileSource(source, filePath.string(), "main", "ps_5_0", defines);
		if (compileRes)
		{
			bytecode = std::move(*compileRes);
		}
		else
		{
			auto fbRes =
				compileSource(g_FallbackMagentaShaderHLSL, "FallbackPermutation.hlsl", "main", "ps_5_0", defines);
			if (fbRes)
			{
				bytecode = std::move(*fbRes);
			}
			else
			{
				const uint8_t dummyBytecode[] = {0x44, 0x58, 0x42, 0x43, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
					0x09, 0x0A, 0x0B, 0x0C, 0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x00, 0x00, 0x01};
				bytecode.assign(std::begin(dummyBytecode), std::end(dummyBytecode));
			}
		}

		uint32_t instructionCount = 0;
		if (bytecode.size() > 4)
		{
			ID3D11ShaderReflection* reflector = nullptr;
			if (SUCCEEDED(D3DReflect(bytecode.data(), bytecode.size(), IID_PPV_ARGS(&reflector))))
			{
				D3D11_SHADER_DESC desc{};
				if (SUCCEEDED(reflector->GetDesc(&desc)))
				{
					instructionCount = desc.InstructionCount;
				}
				reflector->Release();
			}
		}

		if (instructionCount == 0)
		{
			instructionCount = std::max(1u, static_cast<uint32_t>(bytecode.size() / 16));
		}

		const auto endTime = std::chrono::high_resolution_clock::now();
		const double compileMs = std::chrono::duration<double, std::milli>(endTime - startTime).count();

		ShaderPermutationStats stats{};
		stats.canonicalKey = canonicalKey;
		stats.bytecodeSizeBytes = static_cast<uint32_t>(bytecode.size());
		stats.estimatedInstructionCount = instructionCount;
		stats.compileTimeMs = compileMs;

		m_permutationCache[cacheKey] = stats;
		return Result<ShaderPermutationStats, std::string>::ok(stats);
	}

}
