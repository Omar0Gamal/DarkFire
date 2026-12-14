#include "RenderGraph.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>

namespace Core::Renderer
{
	TransientResourcePool::TransientResourcePool(RHI::IRHIDevice& device)
		: m_device(device)
	{
	}

	bool TransientResourcePool::isMatchingDesc(const RHI::GpuTextureDesc& a, const RHI::GpuTextureDesc& b) noexcept
	{
		return a.width == b.width &&
			a.height == b.height &&
			a.depth == b.depth &&
			a.mipLevels == b.mipLevels &&
			a.arraySize == b.arraySize &&
			a.format == b.format &&
			a.bindFlags == b.bindFlags &&
			a.usage == b.usage &&
			a.sampleCount == b.sampleCount;
	}

	std::shared_ptr<RHI::IGpuTexture> TransientResourcePool::acquire(
		const RHI::GpuTextureDesc& desc,
		uint32_t firstPass,
		uint32_t lastPass)
	{
		for (auto& item : m_pool)
		{
			if (isMatchingDesc(item.desc, desc))
			{
				bool overlaps = false;
				for (const auto& interval : item.lifetimeIntervals)
				{
					const uint32_t s = interval.first;
					const uint32_t e = interval.second;
					if (!(lastPass < s || firstPass > e))
					{
						overlaps = true;
						break;
					}
				}
				if (!overlaps)
				{
					item.lifetimeIntervals.emplace_back(firstPass, lastPass);
					return item.texture;
				}
			}
		}

		auto res = m_device.createTexture(desc);
		if (!res.isOk())
		{
			DF_LOG_ERROR("RenderGraph", "Failed to allocate pooled physical texture!");
			return nullptr;
		}

		PooledTexture newPooled{};
		newPooled.texture = *res;
		newPooled.desc = desc;
		newPooled.lifetimeIntervals.emplace_back(firstPass, lastPass);
		m_pool.push_back(std::move(newPooled));
		return m_pool.back().texture;
	}

	void TransientResourcePool::resetFrame()
	{
		for (auto& item : m_pool)
		{
			item.lifetimeIntervals.clear();
		}
	}

	uint32_t TransientResourcePool::getAllocatedTextureCount() const noexcept
	{
		return static_cast<uint32_t>(m_pool.size());
	}
}
