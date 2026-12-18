#include "RenderGraph.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/Profiling/Profiler.h"
#include <algorithm>
#include <queue>
#include <unordered_set>

namespace df::renderer
{
	// RGPassBuilder
	RGPassBuilder::RGPassBuilder(RenderGraph& graph, uint32_t passIndex)
		: m_graph(graph)
		, m_passIndex(passIndex)
	{
	}

	void RGPassBuilder::readTexture(RGTextureHandle handle)
	{
		m_graph.addPassRead(m_passIndex, handle);
	}

	void RGPassBuilder::writeTexture(RGTextureHandle handle, RGResourceAccess access)
	{
		m_graph.addPassWrite(m_passIndex, handle, access);
	}

	// RGPassContext
	RGPassContext::RGPassContext(const RenderGraph& graph, rhi::IDeviceContext& context)
		: m_graph(graph)
		, m_context(context)
	{
	}

	std::shared_ptr<rhi::IGpuTexture> RGPassContext::getTexture(RGTextureHandle handle) const
	{
		return m_graph.getPhysicalTexture(handle);
	}

	// RenderGraph
	RenderGraph::RenderGraph(rhi::IRHIDevice& device)
		: m_ownedPool(std::make_unique<TransientResourcePool>(device))
		, m_pool(*m_ownedPool)
	{
	}

	RenderGraph::RenderGraph(TransientResourcePool& pool)
		: m_ownedPool(nullptr)
		, m_pool(pool)
	{
	}

	RGTextureHandle RenderGraph::declareTransientTexture(std::string name, const rhi::GpuTextureDesc& desc)
	{
		const uint32_t id = static_cast<uint32_t>(m_textures.size());
		TextureNode node{};
		node.name = std::move(name);
		node.desc = desc;
		node.isExternal = false;
		node.isTemporalHistory = false;
		m_textures.push_back(std::move(node));
		m_transientTextureCount++;
		return RGTextureHandle{id};
	}

	RGTextureHandle RenderGraph::importExternalTexture(std::string name, std::shared_ptr<rhi::IGpuTexture> texture,
		bool isTemporalHistory)
	{
		const uint32_t id = static_cast<uint32_t>(m_textures.size());
		TextureNode node{};
		node.name = std::move(name);
		if (texture)
		{
			node.desc = texture->getDesc();
		}
		node.isExternal = true;
		node.isTemporalHistory = isTemporalHistory;
		node.externalTexture = std::move(texture);
		node.physicalTexture = node.externalTexture;
		m_textures.push_back(std::move(node));
		return RGTextureHandle{id};
	}

	void RenderGraph::addPass(std::string name, bool hasSideEffects, SetupFn setup, ExecuteFn execute)
	{
		const uint32_t passIdx = static_cast<uint32_t>(m_passes.size());
		PassNode node{};
		node.name = std::move(name);
		node.hasSideEffects = hasSideEffects;
		node.setup = std::move(setup);
		node.execute = std::move(execute);
		m_passes.push_back(std::move(node));

		if (m_passes[passIdx].setup)
		{
			RGPassBuilder builder(*this, passIdx);
			m_passes[passIdx].setup(builder);
		}
	}

	void RenderGraph::addPassRead(uint32_t passIndex, RGTextureHandle handle)
	{
		if (passIndex < m_passes.size() && handle.isValid())
		{
			m_passes[passIndex].reads.push_back(handle);
		}
	}

	void RenderGraph::addPassWrite(uint32_t passIndex, RGTextureHandle handle, RGResourceAccess access)
	{
		if (passIndex < m_passes.size() && handle.isValid())
		{
			m_passes[passIndex].writes.emplace_back(handle, access);
		}
	}

	std::shared_ptr<rhi::IGpuTexture> RenderGraph::getPhysicalTexture(RGTextureHandle handle) const
	{
		if (!handle.isValid() || handle.id >= m_textures.size())
		{
			return nullptr;
		}
		return m_textures[handle.id].physicalTexture;
	}

	uint32_t RenderGraph::getPhysicalAllocatedTextureCount() const noexcept
	{
		return m_pool.getAllocatedTextureCount();
	}

	bool RenderGraph::compile()
	{
		DF_PROFILE_SCOPE("RenderGraph::Compile");
		m_compiledPassIndices.clear();
		m_compiledPassNames.clear();
		m_activePassCount = 0;
		m_culledPassCount = 0;

		const size_t passCount = m_passes.size();
		if (passCount == 0)
		{
			return true;
		}

		// 1. Discover Producer->Consumer dependencies between passes
		PassAdjacency adj(passCount);
		PassAdjacency revAdj(passCount);
		buildPassDependencies(adj, revAdj);

		// 2. Dead-Pass Culling via backward reachability from roots
		const std::vector<bool> isReachable = cullUnreachablePasses(revAdj);

		// 3. Topological Sort of active passes using Kahn's algorithm
		if (!scheduleActivePasses(adj, isReachable)) return false;

		// 4. Compute resource lifetimes across active pass schedule
		computeTextureLifetimes();

		// 5. Allocate physical textures from TransientResourcePool
		for (auto& tex : m_textures)
		{
			if (tex.isExternal)
			{
				tex.physicalTexture = tex.externalTexture;
			}
			else if (tex.firstPass != UINT32_MAX)
			{
				tex.physicalTexture = m_pool.acquire(tex.desc, tex.firstPass, tex.lastPass);
			}
		}

		return true;
	}

	// RAW edges from the last writer to each reader, WAW edges between writers and WAR edges from readers to the
	// next writer, in declaration order.
	void RenderGraph::buildPassDependencies(PassAdjacency& adj, PassAdjacency& revAdj) const
	{
		const size_t passCount = m_passes.size();
		std::vector<uint32_t> lastWriter(m_textures.size(), UINT32_MAX);
		std::vector<std::vector<uint32_t>> readersSinceLastWrite(m_textures.size());

		for (uint32_t i = 0; i < passCount; ++i)
		{
			auto addEdge = [&](uint32_t u, uint32_t v)
			{
				if (u != v && u < passCount && v < passCount)
				{
					if (std::find(adj[u].begin(), adj[u].end(), v) == adj[u].end())
					{
						adj[u].push_back(v);
						revAdj[v].push_back(u);
					}
				}
			};

			// For reads: RAW dependency on last writer
			for (const auto& readHandle : m_passes[i].reads)
			{
				if (readHandle.id < m_textures.size())
				{
					const uint32_t w = lastWriter[readHandle.id];
					if (w != UINT32_MAX)
					{
						addEdge(w, i);
					}
				}
			}

			// For writes: WAW on last writer, WAR on previous readers
			for (const auto& [writeHandle, access] : m_passes[i].writes)
			{
				if (writeHandle.id < m_textures.size())
				{
					const uint32_t w = lastWriter[writeHandle.id];
					if (w != UINT32_MAX)
					{
						addEdge(w, i);
					}
					for (uint32_t r : readersSinceLastWrite[writeHandle.id])
					{
						addEdge(r, i);
					}
				}
			}

			// Update state
			for (const auto& readHandle : m_passes[i].reads)
			{
				if (readHandle.id < m_textures.size())
				{
					readersSinceLastWrite[readHandle.id].push_back(i);
				}
			}
			for (const auto& [writeHandle, access] : m_passes[i].writes)
			{
				if (writeHandle.id < m_textures.size())
				{
					lastWriter[writeHandle.id] = i;
					readersSinceLastWrite[writeHandle.id].clear();
				}
			}
		}
	}

	// Roots are passes with side effects or that write an imported/external texture (backbuffer or temporal
	// history); everything they do not depend on is culled.
	std::vector<bool> RenderGraph::cullUnreachablePasses(const PassAdjacency& revAdj)
	{
		const size_t passCount = m_passes.size();
		std::vector<bool> isRoot(passCount, false);
		for (uint32_t i = 0; i < passCount; ++i)
		{
			if (m_passes[i].hasSideEffects)
			{
				isRoot[i] = true;
				continue;
			}
			for (const auto& [writeHandle, access] : m_passes[i].writes)
			{
				if (writeHandle.id < m_textures.size())
				{
					const auto& tex = m_textures[writeHandle.id];
					if (tex.isExternal)
					{
						isRoot[i] = true;
						break;
					}
				}
			}
		}

		std::vector<bool> isReachable(passCount, false);
		std::queue<uint32_t> queue;
		for (uint32_t i = 0; i < passCount; ++i)
		{
			if (isRoot[i])
			{
				isReachable[i] = true;
				queue.push(i);
			}
		}

		while (!queue.empty())
		{
			const uint32_t curr = queue.front();
			queue.pop();
			for (uint32_t pred : revAdj[curr])
			{
				if (!isReachable[pred])
				{
					isReachable[pred] = true;
					queue.push(pred);
				}
			}
		}

		for (uint32_t i = 0; i < passCount; ++i)
		{
			m_passes[i].culled = !isReachable[i];
			if (m_passes[i].culled)
			{
				m_culledPassCount++;
			}
			else
			{
				m_activePassCount++;
			}
		}
		return isReachable;
	}

	bool RenderGraph::scheduleActivePasses(const PassAdjacency& adj, const std::vector<bool>& isReachable)
	{
		const size_t passCount = m_passes.size();
		std::vector<uint32_t> inDegree(passCount, 0);
		for (uint32_t u = 0; u < passCount; ++u)
		{
			if (!isReachable[u]) continue;
			for (uint32_t v : adj[u])
			{
				if (isReachable[v])
				{
					inDegree[v]++;
				}
			}
		}

		// Lowest index first: every dependency edge points from an earlier pass to a later one, so this yields the
		// declaration order. Passes also depend on each other through state the graph does not track (buffers,
		// bound pipeline state), so independent passes must not be reordered.
		std::priority_queue<uint32_t, std::vector<uint32_t>, std::greater<uint32_t>> topoQueue;
		for (uint32_t i = 0; i < passCount; ++i)
		{
			if (isReachable[i] && inDegree[i] == 0)
			{
				topoQueue.push(i);
			}
		}

		while (!topoQueue.empty())
		{
			const uint32_t u = topoQueue.top();
			topoQueue.pop();
			m_compiledPassIndices.push_back(u);
			m_compiledPassNames.push_back(m_passes[u].name);

			for (uint32_t v : adj[u])
			{
				if (isReachable[v])
				{
					inDegree[v]--;
					if (inDegree[v] == 0)
					{
						topoQueue.push(v);
					}
				}
			}
		}

		if (m_compiledPassIndices.size() != m_activePassCount)
		{
			DF_LOG_ERROR("RenderGraph", "Cyclic dependency detected among active passes!");
			return false;
		}
		return true;
	}

	void RenderGraph::computeTextureLifetimes()
	{
		for (auto& tex : m_textures)
		{
			tex.firstPass = UINT32_MAX;
			tex.lastPass = 0;
		}

		for (uint32_t scheduleIdx = 0; scheduleIdx < static_cast<uint32_t>(m_compiledPassIndices.size()); ++scheduleIdx)
		{
			const uint32_t passIdx = m_compiledPassIndices[scheduleIdx];
			auto updateTexLifetime = [&](RGTextureHandle handle)
			{
				if (handle.id < m_textures.size())
				{
					auto& tex = m_textures[handle.id];
					if (tex.firstPass == UINT32_MAX)
					{
						tex.firstPass = scheduleIdx;
					}
					tex.lastPass = std::max(tex.lastPass, scheduleIdx);
				}
			};

			for (const auto& readHandle : m_passes[passIdx].reads)
			{
				updateTexLifetime(readHandle);
			}
			for (const auto& [writeHandle, access] : m_passes[passIdx].writes)
			{
				updateTexLifetime(writeHandle);
			}
		}
	}

	void RenderGraph::execute(rhi::IDeviceContext& context)
	{
		DF_PROFILE_SCOPE("RenderGraph::Execute");
		m_resolvedHazardCount = 0;
		m_resourceStates.clear();

		for (uint32_t passIdx : m_compiledPassIndices)
		{
			const auto& pass = m_passes[passIdx];

			// Hazard validation for writes
			for (const auto& [writeHandle, access] : pass.writes)
			{
				auto tex = getPhysicalTexture(writeHandle);
				if (!tex) continue;
				const auto* rawTex = tex.get();
				if (RGResourceAccess* state = findResourceState(rawTex))
				{
					const RGResourceAccess oldAccess = *state;
					if (oldAccess == RGResourceAccess::SRV &&
						(access == RGResourceAccess::RTV || access == RGResourceAccess::DSV ||
							access == RGResourceAccess::UAV))
					{
						m_resolvedHazardCount++;
					}
					else if (oldAccess != access &&
							 ((oldAccess == RGResourceAccess::RTV && access == RGResourceAccess::DSV) ||
								 (oldAccess == RGResourceAccess::DSV && access == RGResourceAccess::RTV)))
					{
						m_resolvedHazardCount++;
					}
					*state = access;
				}
				else
				{
					m_resourceStates.emplace_back(rawTex, access);
				}
			}

			// Hazard validation for reads
			for (const auto& readHandle : pass.reads)
			{
				auto tex = getPhysicalTexture(readHandle);
				if (!tex) continue;
				const auto* rawTex = tex.get();
				if (RGResourceAccess* state = findResourceState(rawTex))
				{
					const RGResourceAccess oldAccess = *state;
					if ((oldAccess == RGResourceAccess::RTV || oldAccess == RGResourceAccess::DSV ||
							oldAccess == RGResourceAccess::UAV) &&
						oldAccess != RGResourceAccess::SRV)
					{
						m_resolvedHazardCount++;
					}
					*state = RGResourceAccess::SRV;
				}
				else
				{
					m_resourceStates.emplace_back(rawTex, RGResourceAccess::SRV);
				}
			}

			// Execute pass callback
			RGPassContext passCtx(*this, context);
			if (pass.execute)
			{
				pass.execute(passCtx);
			}
		}
	}

	RGResourceAccess* RenderGraph::findResourceState(const rhi::IGpuTexture* texture) noexcept
	{
		for (auto& [tracked, access] : m_resourceStates)
		{
			if (tracked == texture) return &access;
		}
		return nullptr;
	}

	void RenderGraph::reset()
	{
		DF_PROFILE_SCOPE("RenderGraph::Reset");
		m_passes.clear();
		m_textures.clear();
		m_compiledPassIndices.clear();
		m_compiledPassNames.clear();
		m_resourceStates.clear();
		m_activePassCount = 0;
		m_culledPassCount = 0;
		m_transientTextureCount = 0;
		m_resolvedHazardCount = 0;
		m_pool.resetFrame();
	}
}
