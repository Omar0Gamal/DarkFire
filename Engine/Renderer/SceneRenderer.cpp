#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Runtime/EngineContext.h"
#include "Engine/Renderer/DebugRenderer.h"
#include "Engine/Core/Memory/MemorySystem.h"
#if defined(TRACY_ENABLE)
	#include "tracy/TracyD3D11.hpp"
#endif
#include <algorithm>
#include <array>
#include <cstring>
#include <d3d11.h>

namespace Core::Renderer
{
	void SceneRenderer::render(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("SceneRenderer::Render");
		if (view.width != m_width || view.height != m_height)
		{
			resize(view.width, view.height);
		}

		m_drawCallCount = 0;
		m_batchCount = 0;
		m_instanceCount = 0;
		m_uploadRing.reset();

		if (!m_context) return;

		// Hoist global samplers to VS and PS slots once per frame
		if (m_samplerLinearWrap)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_LINEAR_WRAP, m_samplerLinearWrap);
			m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_samplerLinearWrap);
		}
		if (m_samplerAnisoWrap)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_ANISO_WRAP, m_samplerAnisoWrap);
			m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_samplerAnisoWrap);
		}
		if (m_samplerLinearClamp)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_LINEAR_CLAMP, m_samplerLinearClamp);
			m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_samplerLinearClamp);
		}
		if (m_samplerPointClamp)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_POINT_CLAMP, m_samplerPointClamp);
			m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_samplerPointClamp);
		}
		if (m_samplerShadow)
		{
			m_context->setSamplerVS(DF_SLOT_SMP_SHADOW, m_samplerShadow);
			m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_samplerShadow);
		}

		// 1. Update PerFrame Constant Buffer with real elapsed time and frame index
		float dt = 0.016666f;
		m_totalTime += dt;
		m_frameIndex++;

		CBPerFrame frameData{};
		frameData.time = m_totalTime;
		frameData.deltaTime = dt;
		frameData.frameIndex = m_frameIndex;
		m_context->updateSubresource(m_cbFrame, &frameData, sizeof(frameData));
		m_context->setConstantBufferVS(DF_SLOT_CB_PER_FRAME, m_cbFrame);
		m_context->setConstantBufferPS(DF_SLOT_CB_PER_FRAME, m_cbFrame);
		m_context->setConstantBufferHS(DF_SLOT_CB_PER_FRAME, m_cbFrame);
		m_context->setConstantBufferDS(DF_SLOT_CB_PER_FRAME, m_cbFrame);

		// 2. Update PerView Constant Buffer with Halton(2, 3) 8-Phase Subpixel Jitter for TAA
		m_enableTAA = scene.environment.enableTAA;
		Math::Matrix proj = scene.camera.projMatrix;

		if (m_prevCameraViewMatrix == Math::Matrix::Identity)
		{
			m_isCameraMoving = false;
		}
		else
		{
			float diff = 0.0f;
			const float* m1 = reinterpret_cast<const float*>(&scene.camera.viewMatrix);
			const float* m2 = reinterpret_cast<const float*>(&m_prevCameraViewMatrix);
			for (int i = 0; i < 16; ++i) diff += std::abs(m1[i] - m2[i]);
			m_isCameraMoving = (diff > 1e-4f);
		}
		m_prevCameraViewMatrix = scene.camera.viewMatrix;

		if (m_enableTAA && view.width > 0 && view.height > 0)
		{
			uint32_t jitterPhase = (m_frameIndex % 8) + 1;
			float jx = halton(jitterPhase, 2) - 0.5f;
			float jy = halton(jitterPhase, 3) - 0.5f;
			m_jitterOffset = Math::Vector2(jx / static_cast<float>(view.width), jy / static_cast<float>(view.height));
			proj._31 += 2.0f * m_jitterOffset.x;
			proj._32 += -2.0f * m_jitterOffset.y;
		}
		else
		{
			m_jitterOffset = Math::Vector2(0.0f, 0.0f);
		}

		Math::Matrix viewProj = scene.camera.viewMatrix * proj;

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
		viewData.viewportSize = Math::Vector2(static_cast<float>(view.width), static_cast<float>(view.height));
		viewData.invViewportSize = Math::Vector2(1.0f / view.width, 1.0f / view.height);
		viewData.prevViewProjMatrix = (m_prevViewProjMatrix == Math::Matrix::Identity) ? viewProj : m_prevViewProjMatrix;
		viewData.jitterOffset = m_jitterOffset;
		viewData.prevJitterOffset = m_prevJitterOffset;
		m_prevJitterOffset = m_jitterOffset;

		m_context->updateSubresource(m_cbView, &viewData, sizeof(viewData));
		m_context->setConstantBufferVS(DF_SLOT_CB_PER_VIEW, m_cbView);
		m_context->setConstantBufferPS(DF_SLOT_CB_PER_VIEW, m_cbView);
		m_context->setConstantBufferHS(DF_SLOT_CB_PER_VIEW, m_cbView);
		m_context->setConstantBufferDS(DF_SLOT_CB_PER_VIEW, m_cbView);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, m_cbView);

		// 3. Update PerPass Constant Buffer
		CBPerPass passData{};
		passData.ambientLightColor = Math::Vector4(
			scene.environment.ambientColor.x,
			scene.environment.ambientColor.y,
			scene.environment.ambientColor.z,
			scene.environment.skyIntensity * scene.environment.skyLightingScale
		);
		passData.skyZenithColor = scene.environment.skyColor;
		passData.skyHorizonColor = scene.environment.horizonColor;
		passData.skyGroundColor = scene.environment.groundColor;

		if (scene.environment.enableFog)
		{
			passData.fogColorDensity = Math::Vector4(
				scene.environment.fogColor.x,
				scene.environment.fogColor.y,
				scene.environment.fogColor.z,
				scene.environment.fogDensity
			);
			passData.fogParams = Math::Vector4(
				scene.environment.fogHeightFalloff,
				scene.environment.fogSunScattering,
				scene.environment.enablePCSS ? 1.0f : 0.0f,
				scene.environment.enableContactShadows ? 1.0f : 0.0f
			);
		}
		else
		{
			passData.fogColorDensity = Math::Vector4(0.0f, 0.0f, 0.0f, 0.0f);
			passData.fogParams = Math::Vector4(
				0.08f,
				0.35f,
				scene.environment.enablePCSS ? 1.0f : 0.0f,
				scene.environment.enableContactShadows ? 1.0f : 0.0f
			);
		}

		float tessFactor = std::clamp(scene.environment.tessellationFactor, 1.0f, 16.0f);
		passData.shGridMin = Math::Vector4(tessFactor, 2.0f, 28.0f, 0.45f);
		passData.shGridMax = Math::Vector4(
			scene.environment.iblBoxCenter.x,
			scene.environment.iblBoxCenter.y,
			scene.environment.iblBoxCenter.z,
			scene.environment.enableBoxProjectedIBL ? 1.0f : 0.0f
		);
		passData.probeBoxExtents = Math::Vector4(
			scene.environment.iblBoxExtents.x,
			scene.environment.iblBoxExtents.y,
			scene.environment.iblBoxExtents.z,
			scene.environment.iblBoxIntensity
		);

		passData.lightCount = static_cast<uint32_t>(std::min<size_t>(scene.lights.size(), 64));
		passData.pad2 = Math::Vector3(static_cast<float>(scene.environment.debugView), 0.0f, 0.0f);
		m_context->updateSubresource(m_cbPass, &passData, sizeof(passData));
		m_context->setConstantBufferPS(DF_SLOT_CB_PER_PASS, m_cbPass);
		m_context->setConstantBufferHS(DF_SLOT_CB_PER_PASS, m_cbPass);
		m_context->setConstantBufferDS(DF_SLOT_CB_PER_PASS, m_cbPass);

		// 4. Update Lights Buffer (Primary shadow caster placed at index 0)
		if (!scene.lights.empty() && m_bufLights)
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
			for (uint32_t i = 0; i < passData.lightCount; ++i)
			{
				const auto& l = m_orderedLights[i];
				LightData ld{};
				ld.positionType = Math::Vector4(l.position.x, l.position.y, l.position.z, static_cast<float>(l.type));
				ld.directionRange = Math::Vector4(l.direction.x, l.direction.y, l.direction.z, l.range);
				ld.colorIntensity = Math::Vector4(l.color.x, l.color.y, l.color.z, l.intensity);
				ld.spotAnglesPad = Math::Vector4(std::cos(l.innerConeAngle), std::cos(l.outerConeAngle), 0.0f, 0.0f);
				lightArray[i] = ld;
			}
			m_context->updateSubresource(m_bufLights, lightArray.data(), sizeof(LightData) * 64);
		}

		// 5. Update Pre-Convolved Environment IBL Texture
		updateProceduralEnvIBL(scene);

		// 6. Update Clustered Dynamic Lighting (16x16x24 Clusters)
		updateClusters(scene, view);

		// 7. Execute Active Render Pipeline
		executePasses(scene, view);
		m_prevViewProjMatrix = viewProj;

#if defined(TRACY_ENABLE)
		if (m_tracyD3D11Ctx)
		{
			auto* d3d11Ctx = static_cast<tracy::D3D11Ctx*>(m_tracyD3D11Ctx);
			TracyD3D11Collect(d3d11Ctx);
		}
#endif

		DF_PROFILE_PLOT("Renderer.DrawCalls", static_cast<int64_t>(m_drawCallCount));
		DF_PROFILE_PLOT("Renderer.Batches", static_cast<int64_t>(m_batchCount));
		DF_PROFILE_PLOT("Renderer.Instances", static_cast<int64_t>(m_instanceCount));
		DF_PROFILE_PLOT("RHI.UploadRingKB", static_cast<int64_t>(m_uploadRing.getAllocatedBytes() / 1024));
		DF_PROFILE_PLOT("Memory.ActiveHeapKB", static_cast<int64_t>(Core::MemorySystem::Get().GetTotalStats().activeBytes / 1024));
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
		if (!m_bufClusterAABBs || !m_bufClusterGrid || !m_bufClusterLightIndices || !m_csClusterBuild.isValid() || !m_csClusterAssign.isValid())
		{
			return;
		}

		// 1. Rebuild Cluster AABBs if viewport dimensions or near/far planes changed
		bool needBuild = !m_clustersBuilt ||
			m_prevClusterWidth != view.width ||
			m_prevClusterHeight != view.height ||
			std::abs(m_prevClusterNearZ - scene.camera.nearZ) > 0.001f ||
			std::abs(m_prevClusterFarZ - scene.camera.farZ) > 0.001f;

		if (needBuild)
		{
			CBClusterBuild buildData{};
			buildData.invProjection = scene.camera.projMatrix.Invert();
			buildData.tileDimensions = Math::Vector2(static_cast<float>(view.width) / 16.0f, static_cast<float>(view.height) / 16.0f);
			buildData.viewportSize = Math::Vector2(static_cast<float>(view.width), static_cast<float>(view.height));
			buildData.nearZ = scene.camera.nearZ;
			buildData.farZ = scene.camera.farZ;

			m_csClusterBuild.setConstants(*m_context, buildData);
			m_csClusterBuild.setOutputBuffer(*m_context, 0, m_bufClusterAABBs);
			m_csClusterBuild.dispatchThreads(*m_context, 16, 16, 24, 16, 16, 1);

			m_clustersBuilt = true;
			m_prevClusterWidth = view.width;
			m_prevClusterHeight = view.height;
			m_prevClusterNearZ = scene.camera.nearZ;
			m_prevClusterFarZ = scene.camera.farZ;
		}

		// 2. Assign dynamic lights to clusters
		uint32_t zero = 0;
		if (m_bufClusterCounter)
		{
			m_context->updateSubresource(m_bufClusterCounter, &zero, sizeof(zero));
		}

		CBClusterAssign assignData{};
		assignData.viewMatrix = scene.camera.viewMatrix;
		assignData.lightCount = static_cast<uint32_t>(std::min<size_t>(scene.lights.size(), 64));
		assignData.maxIndices = 6144 * 64;

		m_csClusterAssign.setConstants(*m_context, assignData);
		m_csClusterAssign.setInputBuffer(*m_context, 0, m_bufClusterAABBs);
		m_csClusterAssign.setInputBuffer(*m_context, 1, m_bufLights);
		m_csClusterAssign.setOutputBuffer(*m_context, 0, m_bufClusterGrid);
		m_csClusterAssign.setOutputBuffer(*m_context, 1, m_bufClusterLightIndices);
		m_csClusterAssign.setOutputBuffer(*m_context, 2, m_bufClusterCounter);
		m_csClusterAssign.dispatchThreads(*m_context, 16, 16, 24, 8, 8, 4);

		// Unbind UAVs and bind cluster buffers to Pixel Shader slots
		m_context->setUnorderedAccessBufferCS(0, nullptr);
		m_context->setUnorderedAccessBufferCS(1, nullptr);
		m_context->setUnorderedAccessBufferCS(2, nullptr);

		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_bufClusterGrid);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_bufClusterLightIndices);
	}


	void SceneRenderer::beginGpuPassZone(const char* passName)
	{
#if defined(TRACY_ENABLE)
		if (m_tracyD3D11Ctx && passName && m_gpuZoneDepth < 16)
		{
			static_assert(sizeof(tracy::D3D11ZoneScope) <= 32, "tracy::D3D11ZoneScope exceeds slot size");
			auto* ctx = static_cast<tracy::D3D11Ctx*>(m_tracyD3D11Ctx);
			auto* scopeMem = reinterpret_cast<tracy::D3D11ZoneScope*>(&m_gpuZoneStorage[m_gpuZoneDepth * 4]);
			new (scopeMem) tracy::D3D11ZoneScope(
				ctx,
				0,
				"SceneRenderer",
				13,
				passName,
				std::strlen(passName),
				passName,
				std::strlen(passName),
				true
			);
			++m_gpuZoneDepth;
		}
#else
		(void)passName;
#endif
	}

	void SceneRenderer::endGpuPassZone()
	{
#if defined(TRACY_ENABLE)
		if (m_gpuZoneDepth > 0)
		{
			--m_gpuZoneDepth;
			auto* scopeMem = reinterpret_cast<tracy::D3D11ZoneScope*>(&m_gpuZoneStorage[m_gpuZoneDepth * 4]);
			scopeMem->~D3D11ZoneScope();
		}
#endif
	}


	void RenderPipeline::execute(SceneRenderer& renderer, const RenderScene& scene, const RenderView& view)
	{
		for (auto& pass : m_passes)
		{
			if (pass && pass->isEnabled())
			{
				const char* passName = pass->getName().data();
				DF_PROFILE_SCOPE_COLOR(passName, 0x33AAFF);
				renderer.beginGpuPassZone(passName);
				pass->execute(renderer, scene, view);
				renderer.endGpuPassZone();
			}
		}
	}
}