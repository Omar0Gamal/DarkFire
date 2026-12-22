#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/EngineContext.h"
#include "Engine/Renderer/DebugRenderer.h"
#include "Engine/Core/Memory/MemorySystem.h"
#if defined(TRACY_ENABLE)
#include "tracy/TracyD3D11.hpp"
#endif
#include <algorithm>
#include <array>
#include <cstring>
#include <d3d11.h>

namespace df::renderer
{
	void SceneRenderer::render(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("SceneRenderer::Render");
		activateViewSlot(std::min(view.viewSlot, kMaxViewSlots - 1));
		if (view.width != m_width || view.height != m_height)
		{
			resize(view.width, view.height);
		}

		m_stats.drawCallCount = 0;
		m_stats.batchCount = 0;
		m_stats.instanceCount = 0;
		m_uploadRing.reset();

		if (!m_context) return;
		m_gpuZones.timer.beginFrame();

		bindFrameSamplers();
		updateFrameConstants();
		const math::Matrix viewProj = updateViewConstants(scene, view);
		const uint32_t lightCount = updatePassConstants(scene);
		updateLightsBuffer(scene, lightCount);

		// 5. Update Pre-Convolved Environment IBL Texture
		updateProceduralEnvIBL(scene);

		// 6. Update Clustered Dynamic Lighting (16x16x24 Clusters)
		updateClusters(scene, view);

		// 7. Execute Active Render Pipeline
		executePasses(scene, view);
		m_temporal.prevViewProjMatrix = viewProj;

		recordFrameStats();
		m_gpuZones.timer.endFrame();
	}

	void SceneRenderer::bindFrameSamplers()
	{
		// Hoist global samplers to VS and PS slots once per frame
		if (m_states.samplerLinearWrap)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
			m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		}
		if (m_states.samplerAnisoWrap)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);
			m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);
		}
		if (m_states.samplerLinearClamp)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
			m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		}
		if (m_states.samplerPointClamp)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
			m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		}
		if (m_states.samplerShadow)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);
			m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);
		}
	}

	void SceneRenderer::updateFrameConstants()
	{
		// 1. Update PerFrame Constant Buffer with real elapsed time and frame index
		float dt = 0.016666f;
		m_temporal.totalTime += dt;
		m_temporal.frameIndex++;

		CBPerFrame frameData{};
		frameData.time = m_temporal.totalTime;
		frameData.deltaTime = dt;
		frameData.frameIndex = m_temporal.frameIndex;
		m_context->updateSubresource(m_cb.frame, &frameData, sizeof(frameData));
		m_context->setConstantBufferVS(DF_SLOT_CB_PER_FRAME, m_cb.frame);
		m_context->setConstantBufferPS(DF_SLOT_CB_PER_FRAME, m_cb.frame);
		m_context->setConstantBufferHS(DF_SLOT_CB_PER_FRAME, m_cb.frame);
		m_context->setConstantBufferDS(DF_SLOT_CB_PER_FRAME, m_cb.frame);
	}

	// Detects camera motion, applies the TAA jitter to the projection and uploads CBPerView. Returns the jittered
	// view-projection, which becomes next frame's prevViewProjMatrix.
	math::Matrix SceneRenderer::updateViewConstants(const RenderScene& scene, const RenderView& view)
	{
		// 2. Update PerView Constant Buffer with Halton(2, 3) 8-Phase Subpixel Jitter for TAA
		m_temporal.enableTAA = scene.environment.enableTAA;
		math::Matrix proj = scene.camera.projMatrix;

		if (m_temporal.prevCameraViewMatrix == math::Matrix::Identity)
		{
			m_temporal.isCameraMoving = false;
		}
		else
		{
			float diff = 0.0f;
			const float* m1 = reinterpret_cast<const float*>(&scene.camera.viewMatrix);
			const float* m2 = reinterpret_cast<const float*>(&m_temporal.prevCameraViewMatrix);
			for (int i = 0; i < 16; ++i) diff += std::abs(m1[i] - m2[i]);
			m_temporal.isCameraMoving = (diff > 1e-4f);
		}
		m_temporal.prevCameraViewMatrix = scene.camera.viewMatrix;

		// Debug views show raw buffers that never pass through TAA, so they are rendered without the jitter.
		const bool applyJitter = m_temporal.enableTAA && scene.environment.debugView == 0;
		if (applyJitter && view.width > 0 && view.height > 0)
		{
			uint32_t jitterPhase = (m_temporal.frameIndex % 8) + 1;
			float jx = halton(jitterPhase, 2) - 0.5f;
			float jy = halton(jitterPhase, 3) - 0.5f;
			m_temporal.jitterOffset =
				math::Vector2(jx / static_cast<float>(view.width), jy / static_cast<float>(view.height));
			proj._31 += 2.0f * m_temporal.jitterOffset.x;
			proj._32 += -2.0f * m_temporal.jitterOffset.y;
		}
		else
		{
			m_temporal.jitterOffset = math::Vector2(0.0f, 0.0f);
		}

		math::Matrix viewProj = scene.camera.viewMatrix * proj;

		CBPerView viewData{};
		viewData.viewMatrix = scene.camera.viewMatrix;
		viewData.projMatrix = proj;
		viewData.viewProjMatrix = viewProj;
		viewData.invViewMatrix = scene.camera.invViewMatrix;
		viewData.invProjMatrix = proj.Invert();
		viewData.invViewProjMatrix = viewProj.Invert();
		viewData.cameraPosition = scene.camera.position;
		viewData.nearZ = scene.camera.nearZ;
		viewData.cameraForward = scene.camera.forward;
		viewData.farZ = scene.camera.farZ;
		viewData.viewportSize = math::Vector2(static_cast<float>(view.width), static_cast<float>(view.height));
		viewData.invViewportSize = math::Vector2(1.0f / view.width, 1.0f / view.height);
		viewData.prevViewProjMatrix =
			(m_temporal.prevViewProjMatrix == math::Matrix::Identity) ? viewProj : m_temporal.prevViewProjMatrix;
		viewData.jitterOffset = m_temporal.jitterOffset;
		viewData.prevJitterOffset = m_temporal.prevJitterOffset;
		m_temporal.prevJitterOffset = m_temporal.jitterOffset;

		m_context->updateSubresource(m_cb.view, &viewData, sizeof(viewData));
		m_context->setConstantBufferVS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		m_context->setConstantBufferPS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		m_context->setConstantBufferHS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		m_context->setConstantBufferDS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		return viewProj;
	}

	uint32_t SceneRenderer::updatePassConstants(const RenderScene& scene)
	{
		// 3. Update PerPass Constant Buffer
		CBPerPass passData{};
		passData.ambientLightColor = math::Vector4(scene.environment.ambientColor.x, scene.environment.ambientColor.y,
			scene.environment.ambientColor.z, scene.environment.skyIntensity * scene.environment.skyLightingScale);
		passData.skyZenithColor = scene.environment.skyColor;
		passData.skyHorizonColor = scene.environment.horizonColor;
		passData.skyGroundColor = scene.environment.groundColor;

		if (scene.environment.enableFog)
		{
			passData.fogColorDensity = math::Vector4(scene.environment.fogColor.x, scene.environment.fogColor.y,
				scene.environment.fogColor.z, scene.environment.fogDensity);
			passData.fogParams = math::Vector4(scene.environment.fogHeightFalloff, scene.environment.fogSunScattering,
				scene.environment.enablePCSS ? 1.0f : 0.0f, scene.environment.enableContactShadows ? 1.0f : 0.0f);
		}
		else
		{
			passData.fogColorDensity = math::Vector4(0.0f, 0.0f, 0.0f, 0.0f);
			passData.fogParams = math::Vector4(0.08f, 0.35f, scene.environment.enablePCSS ? 1.0f : 0.0f,
				scene.environment.enableContactShadows ? 1.0f : 0.0f);
		}

		float tessFactor = std::clamp(scene.environment.tessellationFactor, 1.0f, 16.0f);
		passData.shGridMin = math::Vector4(tessFactor, 2.0f, 28.0f, 0.45f);
		passData.shGridMax = math::Vector4(scene.environment.iblBoxCenter.x, scene.environment.iblBoxCenter.y,
			scene.environment.iblBoxCenter.z, scene.environment.enableBoxProjectedIBL ? 1.0f : 0.0f);
		passData.probeBoxExtents = math::Vector4(scene.environment.iblBoxExtents.x, scene.environment.iblBoxExtents.y,
			scene.environment.iblBoxExtents.z, scene.environment.iblBoxIntensity);

		passData.lightCount = static_cast<uint32_t>(std::min<size_t>(scene.lights.size(), 64));
		passData.pad2 = math::Vector3(static_cast<float>(scene.environment.debugView), 0.0f, 0.0f);
		m_context->updateSubresource(m_cb.pass, &passData, sizeof(passData));
		m_context->setConstantBufferPS(DF_SLOT_CB_PER_PASS, m_cb.pass);
		m_context->setConstantBufferHS(DF_SLOT_CB_PER_PASS, m_cb.pass);
		m_context->setConstantBufferDS(DF_SLOT_CB_PER_PASS, m_cb.pass);
		return passData.lightCount;
	}

	void SceneRenderer::updateLightsBuffer(const RenderScene& scene, uint32_t lightCount)
	{
		// 4. Update Lights Buffer (Primary shadow caster placed at index 0)
		if (!scene.lights.empty() && m_lighting.lights)
		{
			m_orderedLights.assign(scene.lights.begin(), scene.lights.end());
			// Find primary shadow caster
			int primaryShadowIdx = -1;
			for (size_t i = 0; i < m_orderedLights.size(); ++i)
			{
				if (m_orderedLights[i].type == 0 && m_orderedLights[i].castShadows)
				{
					primaryShadowIdx = static_cast<int>(i);
					break;
				}
			}
			if (primaryShadowIdx < 0)
			{
				for (size_t i = 0; i < m_orderedLights.size(); ++i)
				{
					if (m_orderedLights[i].type == 2 && m_orderedLights[i].castShadows)
					{
						primaryShadowIdx = static_cast<int>(i);
						break;
					}
				}
			}
			if (primaryShadowIdx > 0)
			{
				std::swap(m_orderedLights[0], m_orderedLights[primaryShadowIdx]);
			}

			std::array<LightData, 64> lightArray{};
			for (uint32_t i = 0; i < lightCount; ++i)
			{
				const auto& l = m_orderedLights[i];
				LightData ld{};
				ld.positionType = math::Vector4(l.position.x, l.position.y, l.position.z, static_cast<float>(l.type));
				ld.directionRange = math::Vector4(l.direction.x, l.direction.y, l.direction.z, l.range);
				ld.colorIntensity = math::Vector4(l.color.x, l.color.y, l.color.z, l.intensity);
				ld.spotAnglesPad = math::Vector4(std::cos(l.innerConeAngle), std::cos(l.outerConeAngle), 0.0f, 0.0f);
				lightArray[i] = ld;
			}
			m_context->updateSubresource(m_lighting.lights, lightArray.data(), sizeof(LightData) * 64);
		}
	}

	void SceneRenderer::recordFrameStats()
	{
#if defined(TRACY_ENABLE)
		if (m_gpuZones.tracyContext)
		{
			auto* d3d11Ctx = static_cast<tracy::D3D11Ctx*>(m_gpuZones.tracyContext);
			TracyD3D11Collect(d3d11Ctx);
		}
#endif

		DF_PROFILE_PLOT("Renderer.DrawCalls", static_cast<int64_t>(m_stats.drawCallCount));
		DF_PROFILE_PLOT("Renderer.Batches", static_cast<int64_t>(m_stats.batchCount));
		DF_PROFILE_PLOT("Renderer.Instances", static_cast<int64_t>(m_stats.instanceCount));
		DF_PROFILE_PLOT("RHI.UploadRingKB", static_cast<int64_t>(m_uploadRing.getAllocatedBytes() / 1024));
		DF_PROFILE_PLOT("Memory.ActiveHeapKB",
			static_cast<int64_t>(df::MemorySystem::get().getTotalStats().activeBytes / 1024));
		if (m_context)
		{
			const auto rhiStats = m_context->getStats();
			DF_PROFILE_PLOT("RHI.StateChanges", static_cast<int64_t>(rhiStats.stateChanges));
			DF_PROFILE_PLOT("RHI.RedundantBindsSkipped", static_cast<int64_t>(rhiStats.redundantBindsSkipped));
		}
	}

	float SceneRenderer::halton(uint32_t index, uint32_t base)
	{
		float f = 1.0f;
		float r = 0.0f;
		while (index > 0)
		{
			f /= static_cast<float>(base);
			r += f * static_cast<float>(index % base);
			index /= base;
		}
		return r;
	}

	void SceneRenderer::updateClusters(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("SceneRenderer::UpdateClusters");
		if (!scene.environment.enableClusteredLighting) return;
		if (!m_lighting.clusterAABBs || !m_lighting.clusterGrid || !m_lighting.clusterLightIndices ||
			!m_shaders.csClusterBuild.isValid() || !m_shaders.csClusterAssign.isValid())
		{
			return;
		}

		// 1. Rebuild Cluster AABBs if the viewport or the projection changed. The AABBs come from the inverse
		// projection, so FOV, aspect and ortho/perspective changes matter as much as near/far.
		const math::Matrix& proj = scene.camera.projMatrix;
		const float projTerms[6] = {proj._11, proj._22, proj._33, proj._43, proj._34, proj._44};
		bool projChanged = false;
		for (int t = 0; t < 6; ++t)
		{
			const float a = projTerms[t];
			const float b = m_lighting.prevClusterProjTerms[t];
			if (std::abs(a - b) > 1e-5f * std::max(1.0f, std::abs(b)))
			{
				projChanged = true;
			}
		}
		bool needBuild = !m_lighting.clustersBuilt || projChanged || m_lighting.prevClusterWidth != view.width ||
						 m_lighting.prevClusterHeight != view.height ||
						 std::abs(m_lighting.prevClusterNearZ - scene.camera.nearZ) > 0.001f ||
						 std::abs(m_lighting.prevClusterFarZ - scene.camera.farZ) > 0.001f;

		if (needBuild)
		{
			CBClusterBuild buildData{};
			buildData.invProjection = scene.camera.projMatrix.Invert();
			buildData.tileDimensions =
				math::Vector2(static_cast<float>(view.width) / 16.0f, static_cast<float>(view.height) / 16.0f);
			buildData.viewportSize = math::Vector2(static_cast<float>(view.width), static_cast<float>(view.height));
			buildData.nearZ = scene.camera.nearZ;
			buildData.farZ = scene.camera.farZ;

			m_shaders.csClusterBuild.setConstants(*m_context, buildData);
			m_shaders.csClusterBuild.setOutputBuffer(*m_context, 0, m_lighting.clusterAABBs);
			m_shaders.csClusterBuild.dispatchThreads(*m_context, 16, 16, 24, 16, 16, 1);

			m_lighting.clustersBuilt = true;
			m_lighting.prevClusterWidth = view.width;
			m_lighting.prevClusterHeight = view.height;
			m_lighting.prevClusterNearZ = scene.camera.nearZ;
			m_lighting.prevClusterFarZ = scene.camera.farZ;
			std::copy(std::begin(projTerms), std::end(projTerms), std::begin(m_lighting.prevClusterProjTerms));
		}

		// 2. Assign dynamic lights to clusters
		uint32_t zero = 0;
		if (m_lighting.clusterCounter)
		{
			m_context->updateSubresource(m_lighting.clusterCounter, &zero, sizeof(zero));
		}

		CBClusterAssign assignData{};
		assignData.viewMatrix = scene.camera.viewMatrix;
		assignData.lightCount = static_cast<uint32_t>(std::min<size_t>(scene.lights.size(), 64));
		assignData.maxIndices = 6144 * 64;

		m_shaders.csClusterAssign.setConstants(*m_context, assignData);
		m_shaders.csClusterAssign.setInputBuffer(*m_context, 0, m_lighting.clusterAABBs);
		m_shaders.csClusterAssign.setInputBuffer(*m_context, 1, m_lighting.lights);
		m_shaders.csClusterAssign.setOutputBuffer(*m_context, 0, m_lighting.clusterGrid);
		m_shaders.csClusterAssign.setOutputBuffer(*m_context, 1, m_lighting.clusterLightIndices);
		m_shaders.csClusterAssign.setOutputBuffer(*m_context, 2, m_lighting.clusterCounter);
		m_shaders.csClusterAssign.dispatchThreads(*m_context, 16, 16, 24, 8, 8, 4);

		// Unbind UAVs and bind cluster buffers to Pixel Shader slots
		m_context->setUnorderedAccessBufferCS(0, nullptr);
		m_context->setUnorderedAccessBufferCS(1, nullptr);
		m_context->setUnorderedAccessBufferCS(2, nullptr);

		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_lighting.clusterGrid);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_lighting.clusterLightIndices);
	}

	bool SceneRenderer::enableGpuPassTimer(uint32_t skipFrames)
	{
		m_gpuZones.timer.setSkipFrames(skipFrames);
		return m_gpuZones.timer.enable(m_device.getNativeDevice(), m_device.getNativeContext());
	}

	void SceneRenderer::beginGpuPassZone(const char* passName)
	{
		m_gpuZones.timer.beginPass(passName);
#if defined(TRACY_ENABLE)
		if (m_gpuZones.tracyContext && passName && m_gpuZones.depth < 16)
		{
			static_assert(sizeof(tracy::D3D11ZoneScope) <= 32, "tracy::D3D11ZoneScope exceeds slot size");
			auto* ctx = static_cast<tracy::D3D11Ctx*>(m_gpuZones.tracyContext);
			auto* scopeMem = reinterpret_cast<tracy::D3D11ZoneScope*>(&m_gpuZones.storage[m_gpuZones.depth * 4]);
			new (scopeMem) tracy::D3D11ZoneScope(ctx, 0, "SceneRenderer", 13, passName, std::strlen(passName), passName,
				std::strlen(passName), true);
			++m_gpuZones.depth;
		}
#else
		(void)passName;
#endif
	}

	void SceneRenderer::endGpuPassZone()
	{
		m_gpuZones.timer.endPass();
#if defined(TRACY_ENABLE)
		if (m_gpuZones.depth > 0)
		{
			--m_gpuZones.depth;
			auto* scopeMem = reinterpret_cast<tracy::D3D11ZoneScope*>(&m_gpuZones.storage[m_gpuZones.depth * 4]);
			scopeMem->~D3D11ZoneScope();
		}
#endif
	}

	bool RenderPipeline::isGraphStale() const noexcept
	{
		if (!m_graph || m_graphPasses.size() != m_passes.size()) return true;
		for (size_t i = 0; i < m_passes.size(); ++i)
		{
			if (m_graphPasses[i] != m_passes[i].get()) return true;
		}
		return false;
	}

	// Every pass is a side-effect root that declares no textures, so the graph culls nothing and schedules the
	// passes in list order (its scheduler keeps declaration order for independent passes).
	void RenderPipeline::rebuildGraph(rhi::IRHIDevice& device)
	{
		if (!m_graph) m_graph = std::make_unique<RenderGraph>(device);
		m_graph->reset();
		m_graphPasses.clear();
		for (const auto& passPtr : m_passes)
		{
			IRenderPass* pass = passPtr.get();
			m_graphPasses.push_back(pass);
			if (!pass) continue;

			FrameArgs* args = m_frameArgs.get();
			m_graph->addPass(std::string(pass->getName()), true, {},
				[pass, args](RGPassContext&)
				{
					if (!pass->isEnabled()) return;
					const char* passName = pass->getName().data();
					DF_PROFILE_SCOPE_COLOR(passName, 0x33AAFF);
					args->renderer->beginGpuPassZone(passName);
					pass->execute(*args->renderer, *args->scene, *args->view);
					args->renderer->endGpuPassZone();
				});
		}
		m_graph->compile();
	}

	void RenderPipeline::execute(SceneRenderer& renderer, const RenderScene& scene, const RenderView& view)
	{
		auto context = renderer.getDevice().getImmediate();
		if (!context) return;
		if (isGraphStale()) rebuildGraph(renderer.getDevice());

		*m_frameArgs = FrameArgs{&renderer, &scene, &view};
		m_graph->execute(*context);
		*m_frameArgs = FrameArgs{};
	}
}