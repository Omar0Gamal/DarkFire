#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Result.h"
#include "Engine/RHI/IRHI.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace df::renderer
{
	enum class ShaderPermutationFlags : uint32_t
	{
		None = 0,
		HasAlbedoMap = 1 << 0,
		HasNormalMap = 1 << 1,
		HasOrmMap = 1 << 2,
		HasEmissive = 1 << 3,
		AlphaCutout = 1 << 4,
		Clearcoat = 1 << 5,
		Anisotropy = 1 << 6,
		Subsurface = 1 << 7,
		Cloth = 1 << 8
	};

	inline ShaderPermutationFlags operator|(ShaderPermutationFlags a, ShaderPermutationFlags b) noexcept
	{
		return static_cast<ShaderPermutationFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
	}

	inline ShaderPermutationFlags operator&(ShaderPermutationFlags a, ShaderPermutationFlags b) noexcept
	{
		return static_cast<ShaderPermutationFlags>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
	}

	inline ShaderPermutationFlags& operator|=(ShaderPermutationFlags& a, ShaderPermutationFlags b) noexcept
	{
		a = a | b;
		return a;
	}

	inline bool hasFlag(ShaderPermutationFlags flags, ShaderPermutationFlags flag) noexcept
	{
		return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(flag)) != 0;
	}

	enum class ShaderPassStage : uint8_t
	{
		SurfaceShading = 0,
		DepthPrepass,
		ShadowCaster
	};

	struct DF_API ShaderPermutationStats
	{
		uint32_t canonicalKey = 0;
		uint32_t bytecodeSizeBytes = 0;
		uint32_t estimatedInstructionCount = 0;
		double compileTimeMs = 0.0;
	};

	struct DF_API ShaderParamDesc
	{
		std::string name;
		uint32_t offset = 0;
		uint32_t size = 0;
	};

	struct DF_API ShaderParamLayout
	{
		std::vector<ShaderParamDesc> params;
		uint32_t totalSize = 0;
	};

	class DF_API ShaderLibrary
	{
	public:
		explicit ShaderLibrary(rhi::IRHIDevice& device, std::string shaderDir = "Engine/Shaders");
		~ShaderLibrary() = default;

		Result<std::shared_ptr<rhi::IVertexShader>, std::string> getOrCreateVertexShader(const std::string& shaderName,
			const std::string& entryPoint = "main", const std::vector<std::string>& keywords = {});

		Result<std::shared_ptr<rhi::IPixelShader>, std::string> getOrCreatePixelShader(const std::string& shaderName,
			const std::string& entryPoint = "main", const std::vector<std::string>& keywords = {});

		Result<std::shared_ptr<rhi::IHullShader>, std::string> getOrCreateHullShader(const std::string& shaderName,
			const std::string& entryPoint = "main", const std::vector<std::string>& keywords = {});

		Result<std::shared_ptr<rhi::IDomainShader>, std::string> getOrCreateDomainShader(const std::string& shaderName,
			const std::string& entryPoint = "main", const std::vector<std::string>& keywords = {});

		Result<std::shared_ptr<rhi::IComputeShader>, std::string> loadComputeShader(const std::string& name,
			const std::filesystem::path& path, const std::string& entryPoint = "main");

		[[nodiscard]] std::shared_ptr<rhi::IComputeShader> getComputeShader(const std::string& name) const;

		Result<std::shared_ptr<rhi::IComputeShader>, std::string> getOrCreateComputeShader(
			const std::string& shaderName, const std::string& entryPoint = "main",
			const std::vector<std::string>& keywords = {});

		Result<std::vector<uint8_t>, std::string> compileSource(const std::string& source,
			const std::string& sourceName, const std::string& entryPoint, const std::string& profile,
			const std::vector<std::string>& keywords = {});

		// Milestone 7.2: Material Permutations
		static uint32_t canonicalizePermutationKey(uint32_t rawFlags, ShaderPassStage passStage) noexcept;
		static std::vector<std::string> permutationKeyToDefines(uint32_t canonicalKey);
		Result<ShaderPermutationStats, std::string> cookMaterialPermutation(const std::string& shaderName,
			uint32_t rawFlags, ShaderPassStage passStage = ShaderPassStage::SurfaceShading);

		[[nodiscard]] std::shared_ptr<rhi::IPixelShader> getFallbackPixelShader() const
		{
			return m_fallbackPixelShader;
		}
		[[nodiscard]] const std::string& getLastError() const { return m_lastError; }

		void reloadShaders();

	private:
		rhi::IRHIDevice& m_device;
		std::string m_shaderDir;
		std::string m_lastError;
		std::shared_ptr<rhi::IPixelShader> m_fallbackPixelShader;

		std::unordered_map<std::string, std::shared_ptr<rhi::IVertexShader>> m_vertexShaders;
		std::unordered_map<std::string, std::shared_ptr<rhi::IPixelShader>> m_pixelShaders;
		std::unordered_map<std::string, std::shared_ptr<rhi::IHullShader>> m_hullShaders;
		std::unordered_map<std::string, std::shared_ptr<rhi::IDomainShader>> m_domainShaders;
		std::unordered_map<std::string, std::shared_ptr<rhi::IComputeShader>> m_computeShaders;
		std::unordered_map<std::string, std::vector<uint8_t>> m_bytecodeCache;
		std::unordered_map<std::string, ShaderPermutationStats> m_permutationCache;

		void initializeFallbackShaders();
		static std::string buildKey(const std::string& name, const std::string& entry,
			const std::vector<std::string>& keywords);
	};
}
