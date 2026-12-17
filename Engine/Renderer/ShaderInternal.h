#pragma once
#include "Engine/Renderer/ShaderLibrary.h"
#include <string>
#include <vector>
#include <filesystem>

namespace Core::Renderer
{
	inline constexpr const char* g_FallbackMagentaShaderHLSL = "struct PSInput { float4 pos : SV_Position; };\n"
															   "float4 main(PSInput input) : SV_Target0\n"
															   "{\n"
															   "    return float4(1.0f, 0.0f, 1.0f, 1.0f);\n"
															   "}\n";

	std::filesystem::path resolveShaderFilePath(const std::string& shaderDir, const std::string& shaderName);
	std::vector<uint8_t> tryLoadPrecompiledCSO(const std::string& shaderDir, const std::string& shaderName);
}
