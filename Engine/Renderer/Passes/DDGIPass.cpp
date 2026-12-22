#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/Passes/DDGIInternal.h"
#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <d3d11.h>

namespace df::renderer
{
	namespace
	{
		template<typename T>
		void uploadDDGIStructuredBuffer(rhi::IRHIDevice& device, rhi::IDeviceContext& context,
			std::shared_ptr<rhi::IGpuBuffer>& buf, uint32_t& capacity, const std::vector<T>& vec)
		{
			T fallbackZero{};
			const uint32_t needCount = std::max<uint32_t>(static_cast<uint32_t>(vec.size()), 1u);
			const T* dataPtr = vec.empty() ? &fallbackZero : vec.data();

			if (!buf || needCount > capacity)
			{
				rhi::GpuBufferDesc desc{};
				desc.size = static_cast<size_t>(needCount) * sizeof(T);
				desc.usage = rhi::BufferUsage::Default;
				desc.bindFlags = rhi::BufferBindFlags::ShaderResource;
				desc.structureByteStride = sizeof(T);
				auto res = device.createBuffer(desc, dataPtr);
				if (res.isOk())
				{
					buf = *res;
					capacity = needCount;
				}
			}
			else
			{
				context.updateSubresource(buf, dataPtr, static_cast<size_t>(needCount) * sizeof(T));
			}
		}
	}

	void SceneRenderer::passDDGI(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passDDGI");
		if (!scene.environment.enableDDGI)
		{
			m_ddgi.historyValid = false;
		}
		else if ((m_ddgi.prevOrigin - scene.environment.ddgiOrigin).LengthSquared() > 1e-4f ||
				 (m_ddgi.prevCounts - scene.environment.ddgiProbeCounts).LengthSquared() > 1e-4f ||
				 std::abs(m_ddgi.prevSpacing - scene.environment.ddgiProbeSpacing) > 1e-4f)
		{
			m_ddgi.historyValid = false;
			m_ddgi.prevOrigin = scene.environment.ddgiOrigin;
			m_ddgi.prevCounts = scene.environment.ddgiProbeCounts;
			m_ddgi.prevSpacing = scene.environment.ddgiProbeSpacing;
		}

		// Pack per-submesh / per-mesh analytical proxy primitives and triangle BVH for GPU probe raytracing
		std::vector<detail::DDGIBVHSourceMesh> bvhSources;
		const uint32_t gpuPrimCount = packDDGIPrimitives(scene, bvhSources);

		uploadDDGIBVH(bvhSources);
		trackDDGIDepthInputs(gpuPrimCount);
		CBDDGI cbDDGI = buildDDGIConstants(scene, gpuPrimCount);

		if (!scene.environment.enableDDGI || !m_ddgi.radianceAtlas || !m_ddgi.depthAtlas ||
			!m_shaders.csDDGIRadianceGather.isValid() || !m_shaders.csDDGIDepthGather.isValid())
		{
			return;
		}

		uint32_t countX = static_cast<uint32_t>(std::max(1.0f, scene.environment.ddgiProbeCounts.x));
		uint32_t countY = static_cast<uint32_t>(std::max(1.0f, scene.environment.ddgiProbeCounts.y));
		uint32_t countZ = static_cast<uint32_t>(std::max(1.0f, scene.environment.ddgiProbeCounts.z));
		uint32_t totalProbes = countX * countY * countZ;
		if (totalProbes == 0) return;

		relocateDDGIProbes(gpuPrimCount, countX, countY, countZ, totalProbes, cbDDGI);
		preserveDDGIHistory();
		bindDDGIInputs(scene);
		dispatchDDGIGather(totalProbes);
		accumulateGIReference(scene);
	}

	void SceneRenderer::trackDDGIDepthInputs(uint32_t gpuPrimCount)
	{
		uint64_t h = 14695981039346656037ULL;
		const auto* bytes = reinterpret_cast<const unsigned char*>(m_ddgi.cachedUploadPrimitives.data());
		const size_t byteCount = static_cast<size_t>(gpuPrimCount) * sizeof(DDGIScenePrimitive);
		for (size_t i = 0; i < byteCount; ++i)
		{
			h = (h ^ bytes[i]) * 1099511628211ULL;
		}
		h ^= gpuPrimCount;
		if (!m_ddgi.historyValid)
		{
			m_ddgi.depthFramesRemaining = std::max(m_ddgi.depthFramesRemaining, 1u);
		}
		if (h != m_ddgi.depthPrimitiveHash)
		{
			m_ddgi.depthPrimitiveHash = h;
			m_ddgi.depthFramesRemaining = 180u; // 0.96^180 < 0.1% of the old depth left
		}
	}

	void SceneRenderer::uploadDDGIBVH(const std::vector<detail::DDGIBVHSourceMesh>& bvhSources)
	{
		// Build / upload world-space DDGI Triangle BVH when imported meshes are present
		if (bvhSources.empty())
		{
			m_ddgi.cachedBVHNodeCount = 0u;
			m_ddgi.cachedBVHHash = 0u;
			m_ddgi.cachedBVHTopologyHash = 0u;
			m_ddgi.cachedBVHs.clear();
			m_ddgi.cachedTriangles.clear();
		}
		else
		{
			// A moving mesh changes only the transform hash. Rebuilding the SAH BVH and resetting the probes for that
			// every frame meant GI never accumulated (and relocation + its log ran each frame). Transform-only
			// changes are refit at most every kTransformRebuildInterval frames and keep the probe history;
			// relocation and the history reset are kept for real topology changes.
			constexpr uint32_t kTransformRebuildInterval = 15;
			const uint64_t sceneHash = detail::computeDDGIBVHSceneHash(bvhSources);
			const uint64_t topologyHash = detail::computeDDGIBVHTopologyHash(bvhSources);
			const bool buffersMissing = !m_ddgi.bvhNodesBuffer || !m_ddgi.trianglesBuffer;
			const bool topologyChanged = topologyHash != m_ddgi.cachedBVHTopologyHash;
			const bool transformsChanged = sceneHash != m_ddgi.cachedBVHHash;
			if (m_ddgi.framesSinceBVHBuild < UINT32_MAX) ++m_ddgi.framesSinceBVHBuild;
			if (buffersMissing || topologyChanged ||
				(transformsChanged && m_ddgi.framesSinceBVHBuild >= kTransformRebuildInterval))
			{
				detail::assembleWorldDDGIBVH(bvhSources, m_ddgi.cachedTriangles, m_ddgi.cachedBVHs);
				uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.bvhNodesBuffer, m_ddgi.bvhNodeCapacity,
					m_ddgi.cachedBVHs);
				uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.trianglesBuffer, m_ddgi.triangleCapacity,
					m_ddgi.cachedTriangles);
				m_ddgi.cachedBVHNodeCount = static_cast<uint32_t>(m_ddgi.cachedBVHs.size());
				m_ddgi.cachedBVHHash = sceneHash;
				m_ddgi.framesSinceBVHBuild = 0;
				if (buffersMissing || topologyChanged)
				{
					m_ddgi.historyValid = false;
				}
				m_ddgi.cachedBVHTopologyHash = topologyHash;
			}
		}

		if (!m_ddgi.bvhNodesBuffer || !m_ddgi.trianglesBuffer)
		{
			uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.bvhNodesBuffer, m_ddgi.bvhNodeCapacity,
				m_ddgi.cachedBVHs);
			uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.trianglesBuffer, m_ddgi.triangleCapacity,
				m_ddgi.cachedTriangles);
		}
	}

	CBDDGI SceneRenderer::buildDDGIConstants(const RenderScene& scene, uint32_t gpuPrimCount)
	{
		CBDDGI cbDDGI{};
		cbDDGI.gridOriginSpacing = math::Vector4(scene.environment.ddgiOrigin.x, scene.environment.ddgiOrigin.y,
			scene.environment.ddgiOrigin.z,
			scene.environment.ddgiProbeSpacing > 0.1f ? scene.environment.ddgiProbeSpacing : 2.0f);
		cbDDGI.gridCountsExtents = math::Vector4(scene.environment.ddgiProbeCounts.x,
			scene.environment.ddgiProbeCounts.y, scene.environment.ddgiProbeCounts.z,
			scene.environment.ddgiNormalBias > 0.001f ? scene.environment.ddgiNormalBias : 0.15f);
		// Hysteresis: after a reset the probes take a running average of every frame so far (1 - 1/(n+1)), so
		// each light bounce settles within a few frames; then the steady-state value takes over.
		const float steadyHysteresis = std::clamp(
			scene.environment.ddgiHysteresis > 0.0f ? scene.environment.ddgiHysteresis : 0.95f, 0.965f, 0.985f);
		const float warmupHysteresis = 1.0f - 1.0f / static_cast<float>(m_ddgi.framesSinceReset + 1u);
		cbDDGI.ddgiParams = math::Vector4(
			scene.environment.ddgiEnergyPreservation > 0.0f ? scene.environment.ddgiEnergyPreservation : 0.85f,
			m_ddgi.historyValid ? std::min(steadyHysteresis, warmupHysteresis) : 0.0f,
			scene.environment.ddgiIntensity > 0.0f ? scene.environment.ddgiIntensity : 1.0f,
			scene.environment.enableDDGI ? 1.0f : 0.0f);
		cbDDGI.bounceParams = math::Vector4(std::max(scene.environment.ddgiAlbedoBoost, 1.0f),
			std::clamp(scene.environment.ddgiUnoccludedSkyFraction, 0.0f, 1.0f), 0.0f, 0.0f);
		cbDDGI.ddgiPrimitiveCounts = {gpuPrimCount, m_temporal.frameIndex, m_ddgi.cachedBVHNodeCount,
			static_cast<uint32_t>(scene.environment.skyType)};

		if (m_cb.ddgi)
		{
			m_context->updateSubresource(m_cb.ddgi, &cbDDGI, sizeof(cbDDGI));
			m_context->setConstantBufferCS(DF_SLOT_CB_DDGI, m_cb.ddgi);
		}
		return cbDDGI;
	}

	void SceneRenderer::relocateDDGIProbes(uint32_t gpuPrimCount, uint32_t countX, uint32_t countY, uint32_t countZ,
		uint32_t totalProbes, CBDDGI& cbDDGI)
	{
		// Deterministic CPU probe relocation on grid reset / history invalidation:
		// Pushes probes trapped inside solid geometry or hugging walls cleanly into free space.
		if (!m_ddgi.historyValid && m_ddgi.probeOffsetsBuffer)
		{
			const math::Vector3 origin(cbDDGI.gridOriginSpacing.x, cbDDGI.gridOriginSpacing.y,
				cbDDGI.gridOriginSpacing.z);
			const std::span<const DDGIScenePrimitive> nonBvhSpan(m_ddgi.cachedUploadPrimitives.data(), gpuPrimCount);
			auto probeOffsets = detail::computeDDGIProbeOffsets(origin, countX, countY, countZ,
				cbDDGI.gridOriginSpacing.w, nonBvhSpan, m_ddgi.cachedBVHs, m_ddgi.cachedTriangles, kMaxDDGIProbes);
			m_context->updateSubresource(m_ddgi.probeOffsetsBuffer, probeOffsets.data(),
				sizeof(math::Vector4) * kMaxDDGIProbes);

			if (totalProbes > kMaxDDGIProbes)
			{
				DF_LOG_WARN("DDGI",
					"Probe volume has {} probes ({}x{}x{}) but at most {} are supported; probes past the limit are "
					"inactive and the areas they cover get no indirect light. Increase the spacing or reduce the "
					"counts.",
					totalProbes, countX, countY, countZ, kMaxDDGIProbes);
			}
			uint32_t inactive = 0u, relocated = 0u;
			const uint32_t probeCount = std::min(totalProbes, kMaxDDGIProbes);
			for (uint32_t i = 0; i < probeCount; ++i)
			{
				const math::Vector4& o = probeOffsets[i];
				if (o.w < 0.5f) ++inactive;
				else if (o.x != 0.0f || o.y != 0.0f || o.z != 0.0f) ++relocated;
			}
			DF_LOG_INFO("DDGI",
				"Probe relocation: {} probes, {} active ({} relocated), {} deactivated; {} BVH nodes, {} proxy "
				"primitives",
				probeCount, probeCount - inactive, relocated, inactive, m_ddgi.cachedBVHNodeCount, gpuPrimCount);
		}
	}

	void SceneRenderer::preserveDDGIHistory()
	{
		// Preserve previous frame's atlases in SRV history buffers for temporal hysteresis
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (nativeCtx && m_ddgi.historyValid)
		{
			if (m_ddgi.radianceHistory)
			{
				nativeCtx->CopyResource(static_cast<ID3D11Resource*>(m_ddgi.radianceHistory->getNativeHandle()),
					static_cast<ID3D11Resource*>(m_ddgi.radianceAtlas->getNativeHandle()));
			}
			if (m_ddgi.depthHistory && m_ddgi.depthHistoryStale)
			{
				m_ddgi.depthHistoryStale = false;
				nativeCtx->CopyResource(static_cast<ID3D11Resource*>(m_ddgi.depthHistory->getNativeHandle()),
					static_cast<ID3D11Resource*>(m_ddgi.depthAtlas->getNativeHandle()));
			}
		}
	}

	void SceneRenderer::bindDDGIInputs(const RenderScene& scene)
	{
		if (m_cb.pass) m_context->setConstantBufferCS(DF_SLOT_CB_PER_PASS, m_cb.pass);
		if (m_cb.view) m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		if (m_cb.shadow) m_context->setConstantBufferCS(DF_SLOT_CB_SHADOW, m_cb.shadow);
		if (m_lighting.lights) m_context->setShaderResourceBufferCS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);

		std::shared_ptr<rhi::IGpuTexture> skyTex = resolveSkyTexture(scene);
		auto irradProbe = m_environment.irradianceIBLTexture
							  ? m_environment.irradianceIBLTexture
							  : (m_environment.specularIBLTexture ? m_environment.specularIBLTexture : skyTex);

		if (skyTex) m_context->setShaderResourceCS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);
		if (irradProbe) m_context->setShaderResourceCS(DF_SLOT_TEX_IRRADIANCE_IBL, irradProbe);
		if (m_targets.shadowMapTexture)
			m_context->setShaderResourceCS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		if (m_targets.depthTexture) m_context->setShaderResourceCS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);

		if (m_states.samplerLinearWrap) m_context->setSamplerCS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerLinearClamp) m_context->setSamplerCS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerCS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_states.samplerShadow) m_context->setSamplerCS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);
	}

	void SceneRenderer::dispatchDDGIGather(uint32_t totalProbes)
	{
		// 1. Radiance gather pass (8x8 threads per probe)
		if (m_ddgi.radianceHistory) m_context->setShaderResourceCS(0, m_ddgi.radianceHistory);
		if (m_ddgi.primitivesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_PRIMITIVES, m_ddgi.primitivesBuffer);
		if (m_ddgi.bvhNodesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_BVH_NODES, m_ddgi.bvhNodesBuffer);
		if (m_ddgi.trianglesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_TRIANGLES, m_ddgi.trianglesBuffer);
		if (m_ddgi.probeOffsetsBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_OFFSETS, m_ddgi.probeOffsetsBuffer);
		if (m_ddgi.depthHistory) m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_AUX_DEPTH, m_ddgi.depthHistory);
		m_shaders.csDDGIRadianceGather.setOutput(*m_context, 0, m_ddgi.radianceAtlas);
		m_shaders.csDDGIRadianceGather.dispatchGroups(*m_context, 1, 1, totalProbes);
		m_context->setUnorderedAccessViewCS(0, nullptr);
		m_context->setShaderResourceCS(0, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_AUX_DEPTH, nullptr);

		// 2. Depth gather pass (16x16 threads per probe), only while not converged (see depthFramesRemaining)
		if (m_ddgi.depthFramesRemaining > 0u)
		{
			if (m_ddgi.depthHistory) m_context->setShaderResourceCS(0, m_ddgi.depthHistory);
			m_shaders.csDDGIDepthGather.setOutput(*m_context, 0, m_ddgi.depthAtlas);
			m_shaders.csDDGIDepthGather.dispatchGroups(*m_context, 1, 1, totalProbes);
			m_context->setUnorderedAccessViewCS(0, nullptr);
			m_context->setShaderResourceCS(0, nullptr);
			--m_ddgi.depthFramesRemaining;
			m_ddgi.depthHistoryStale = true;
		}
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_PRIMITIVES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_BVH_NODES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_TRIANGLES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_OFFSETS, nullptr);

		m_ddgi.framesSinceReset = m_ddgi.historyValid ? m_ddgi.framesSinceReset + 1u : 1u;
		m_ddgi.historyValid = true;

		if (m_lighting.lights) m_context->setShaderResourceBufferCS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_IRRADIANCE_IBL, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_DDGI, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_SHADOW, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_PASS, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, nullptr);
	}
}
