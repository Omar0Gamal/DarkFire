#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/RHI/IRHI.h"
#include <filesystem>
#include <memory>
#include <string>

namespace df::renderer
{
	class ShaderLibrary;

	class DF_API ComputeKernel
	{
	public:
		ComputeKernel() = default;
		ComputeKernel(rhi::IGpuDevice& device, ShaderLibrary& shaderLib, const std::string& name,
			const std::filesystem::path& shaderPath, uint32_t constantBufferSize = 0);
		~ComputeKernel() = default;

		ComputeKernel(const ComputeKernel&) = default;
		ComputeKernel& operator=(const ComputeKernel&) = default;
		ComputeKernel(ComputeKernel&&) noexcept = default;
		ComputeKernel& operator=(ComputeKernel&&) noexcept = default;

		bool init(rhi::IGpuDevice& device, ShaderLibrary& shaderLib, const std::string& name,
			const std::filesystem::path& shaderPath, uint32_t constantBufferSize = 0);

		[[nodiscard]] bool isValid() const noexcept;

		void updateConstants(rhi::IGpuContext& ctx, const void* data, size_t size);

		template<typename T>
		void setConstants(rhi::IGpuContext& ctx, const T& data)
		{
			updateConstants(ctx, &data, sizeof(T));
		}

		void setInput(rhi::IGpuContext& ctx, uint32_t slot, rhi::IGpuTexture* tex);
		void setInput(rhi::IGpuContext& ctx, uint32_t slot, const std::shared_ptr<rhi::IGpuTexture>& tex)
		{
			setInput(ctx, slot, tex.get());
		}

		void setInputBuffer(rhi::IGpuContext& ctx, uint32_t slot, rhi::IGpuBuffer* buf);
		void setInputBuffer(rhi::IGpuContext& ctx, uint32_t slot, const std::shared_ptr<rhi::IGpuBuffer>& buf)
		{
			setInputBuffer(ctx, slot, buf.get());
		}

		void setOutput(rhi::IGpuContext& ctx, uint32_t slot, rhi::IGpuTexture* uavTex, uint32_t mipSlice = 0);
		void setOutput(rhi::IGpuContext& ctx, uint32_t slot, const std::shared_ptr<rhi::IGpuTexture>& uavTex,
			uint32_t mipSlice = 0)
		{
			setOutput(ctx, slot, uavTex.get(), mipSlice);
		}

		void setOutputBuffer(rhi::IGpuContext& ctx, uint32_t slot, rhi::IGpuBuffer* uavBuf);
		void setOutputBuffer(rhi::IGpuContext& ctx, uint32_t slot, const std::shared_ptr<rhi::IGpuBuffer>& uavBuf)
		{
			setOutputBuffer(ctx, slot, uavBuf.get());
		}

		void setSampler(rhi::IGpuContext& ctx, uint32_t slot, rhi::IGpuSampler* sampler);
		void setSampler(rhi::IGpuContext& ctx, uint32_t slot, const std::shared_ptr<rhi::IGpuSampler>& sampler)
		{
			setSampler(ctx, slot, sampler.get());
		}

		void dispatchGroups(rhi::IGpuContext& ctx, uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ = 1);

		void dispatchThreads(rhi::IGpuContext& ctx, uint32_t threadsX, uint32_t threadsY, uint32_t threadsZ = 1,
			uint32_t groupSizeX = 8, uint32_t groupSizeY = 8, uint32_t groupSizeZ = 1);

		[[nodiscard]] const std::string& getName() const noexcept { return m_name; }
		[[nodiscard]] const std::shared_ptr<rhi::IComputeShader>& getShader() const noexcept { return m_shader; }
		[[nodiscard]] const std::shared_ptr<rhi::IGpuBuffer>& getConstantBuffer() const noexcept
		{
			return m_constantBuffer;
		}

	private:
		std::string m_name;
		std::shared_ptr<rhi::IComputeShader> m_shader;
		std::shared_ptr<rhi::IGpuBuffer> m_constantBuffer;
	};
}
