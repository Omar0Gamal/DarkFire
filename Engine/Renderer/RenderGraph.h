#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Result.h"
#include "Engine/RHI/IRHI.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Core::Renderer
{
	struct DF_API RGTextureHandle
	{
		uint32_t id = UINT32_MAX;
		[[nodiscard]] bool isValid() const noexcept { return id != UINT32_MAX; }
		[[nodiscard]] bool operator==(const RGTextureHandle& o) const noexcept { return id == o.id; }
		[[nodiscard]] bool operator!=(const RGTextureHandle& o) const noexcept { return id != o.id; }
		[[nodiscard]] bool operator<(const RGTextureHandle& o) const noexcept { return id < o.id; }
	};

	enum class RGResourceAccess : uint8_t
	{
		SRV = 0,
		RTV,
		DSV,
		UAV
	};

	class DF_API TransientResourcePool
	{
	public:
		explicit TransientResourcePool(RHI::IRHIDevice& device);
		~TransientResourcePool() = default;

		TransientResourcePool(const TransientResourcePool&) = delete;
		TransientResourcePool& operator=(const TransientResourcePool&) = delete;

		std::shared_ptr<RHI::IGpuTexture> acquire(
			const RHI::GpuTextureDesc& desc,
			uint32_t firstPass,
			uint32_t lastPass);

		void resetFrame();
		[[nodiscard]] uint32_t getAllocatedTextureCount() const noexcept;

		static bool isMatchingDesc(const RHI::GpuTextureDesc& a, const RHI::GpuTextureDesc& b) noexcept;

	private:
		struct PooledTexture
		{
			std::shared_ptr<RHI::IGpuTexture> texture;
			RHI::GpuTextureDesc desc{};
			std::vector<std::pair<uint32_t, uint32_t>> lifetimeIntervals;
		};

		RHI::IRHIDevice& m_device;
		std::vector<PooledTexture> m_pool;
	};

	class RenderGraph;

	class DF_API RGPassBuilder
	{
	public:
		RGPassBuilder(RenderGraph& graph, uint32_t passIndex);
		~RGPassBuilder() = default;

		void readTexture(RGTextureHandle handle);
		void writeTexture(RGTextureHandle handle, RGResourceAccess access = RGResourceAccess::RTV);

	private:
		RenderGraph& m_graph;
		uint32_t m_passIndex;
	};

	class DF_API RGPassContext
	{
	public:
		RGPassContext(const RenderGraph& graph, RHI::IDeviceContext& context);
		~RGPassContext() = default;

		[[nodiscard]] std::shared_ptr<RHI::IGpuTexture> getTexture(RGTextureHandle handle) const;
		[[nodiscard]] RHI::IDeviceContext& getDeviceContext() const noexcept { return m_context; }

	private:
		const RenderGraph& m_graph;
		RHI::IDeviceContext& m_context;
	};

	class DF_API RenderGraph
	{
	public:
		using SetupFn = std::function<void(RGPassBuilder&)>;
		using ExecuteFn = std::function<void(RGPassContext&)>;

		explicit RenderGraph(RHI::IRHIDevice& device);
		explicit RenderGraph(TransientResourcePool& pool);
		~RenderGraph() = default;

		RenderGraph(const RenderGraph&) = delete;
		RenderGraph& operator=(const RenderGraph&) = delete;

		RGTextureHandle declareTransientTexture(std::string name, const RHI::GpuTextureDesc& desc);
		RGTextureHandle importExternalTexture(
			std::string name,
			std::shared_ptr<RHI::IGpuTexture> texture,
			bool isTemporalHistory = false);

		void addPass(std::string name, bool hasSideEffects, SetupFn setup, ExecuteFn execute);
		void addPass(std::string name, SetupFn setup, ExecuteFn execute)
		{
			addPass(std::move(name), false, std::move(setup), std::move(execute));
		}

		bool compile();
		void execute(RHI::IDeviceContext& context);
		void reset();

		[[nodiscard]] const std::vector<std::string>& getCompiledPassOrder() const noexcept { return m_compiledPassNames; }
		[[nodiscard]] uint32_t getActivePassCount() const noexcept { return m_activePassCount; }
		[[nodiscard]] uint32_t getCulledPassCount() const noexcept { return m_culledPassCount; }
		[[nodiscard]] uint32_t getTransientTextureCount() const noexcept { return m_transientTextureCount; }
		[[nodiscard]] uint32_t getPhysicalAllocatedTextureCount() const noexcept;
		[[nodiscard]] uint32_t getResolvedHazardCount() const noexcept { return m_resolvedHazardCount; }

		[[nodiscard]] std::shared_ptr<RHI::IGpuTexture> getPhysicalTexture(RGTextureHandle handle) const;

		// Called by RGPassBuilder
		void addPassRead(uint32_t passIndex, RGTextureHandle handle);
		void addPassWrite(uint32_t passIndex, RGTextureHandle handle, RGResourceAccess access);

	private:
		struct TextureNode
		{
			std::string name;
			RHI::GpuTextureDesc desc{};
			bool isExternal = false;
			bool isTemporalHistory = false;
			std::shared_ptr<RHI::IGpuTexture> externalTexture;
			std::shared_ptr<RHI::IGpuTexture> physicalTexture;
			uint32_t firstPass = UINT32_MAX;
			uint32_t lastPass = 0;
		};

		struct PassNode
		{
			std::string name;
			bool hasSideEffects = false;
			bool culled = false;
			SetupFn setup;
			ExecuteFn execute;
			std::vector<RGTextureHandle> reads;
			std::vector<std::pair<RGTextureHandle, RGResourceAccess>> writes;
		};

		std::unique_ptr<TransientResourcePool> m_ownedPool;
		TransientResourcePool& m_pool;

		std::vector<TextureNode> m_textures;
		std::vector<PassNode> m_passes;
		std::vector<uint32_t> m_compiledPassIndices;
		std::vector<std::string> m_compiledPassNames;

		uint32_t m_activePassCount = 0;
		uint32_t m_culledPassCount = 0;
		uint32_t m_transientTextureCount = 0;
		uint32_t m_resolvedHazardCount = 0;

		std::unordered_map<const RHI::IGpuTexture*, RGResourceAccess> m_resourceStates;
	};
}
