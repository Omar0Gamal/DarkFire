#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <d3d11.h>

namespace df::renderer
{
	void SceneRenderer::passHiZBuild()
	{
		DF_PROFILE_SCOPE("passHiZBuild");
		if (!m_targets.depthTexture || !m_targets.hiZTexture || !m_shaders.csHiZBuild.isValid())
		{
			return;
		}

		uint32_t width = m_targets.hiZTexture->getDesc().width;
		uint32_t height = m_targets.hiZTexture->getDesc().height;

		math::Vector4 params(static_cast<float>(width), static_cast<float>(height), 1.0f / static_cast<float>(width),
			1.0f / static_cast<float>(height));

		m_shaders.csHiZBuild.setConstants(*m_context, params);
		m_shaders.csHiZBuild.setInput(*m_context, 0, m_targets.depthTexture);
		m_shaders.csHiZBuild.setOutput(*m_context, 0, m_targets.hiZTexture);
		m_shaders.csHiZBuild.dispatchThreads(*m_context, width, height, 1, 8, 8, 1);

		m_context->setUnorderedAccessViewCS(0, nullptr);
		m_context->setShaderResourceCS(0, nullptr);
	}

	void SceneRenderer::passSSR(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passSSR");
		if (!m_targets.ssrTexture) return;

		bool ssrActive = scene.environment.enableSSR;
		if (!ssrActive || !m_shaders.psSSR || !m_targets.depthTexture || !m_targets.normalRoughnessTexture ||
			!m_targets.albedoMetallicTexture)
		{
			m_context->clearRenderTarget(m_targets.ssrTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));
			return;
		}

		m_context->clearRenderTarget(m_targets.ssrTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));
		m_context->setRenderTargets({m_targets.ssrTexture}, nullptr);

		rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psSSR);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		CBSSR cbSSR{};
		cbSSR.ssrParams =
			math::Vector4(scene.environment.ssrMaxDistance > 0.1f ? scene.environment.ssrMaxDistance : 25.0f,
				scene.environment.ssrThickness > 0.01f ? scene.environment.ssrThickness : 0.5f,
				scene.environment.ssrRoughnessCutoff > 0.01f ? scene.environment.ssrRoughnessCutoff : 0.65f,
				scene.environment.ssrIntensity > 0.0f ? scene.environment.ssrIntensity : 1.0f);
		cbSSR.ssrExtra = math::Vector4(1.0f,
			static_cast<float>(scene.environment.ssrStepCount > 0 ? scene.environment.ssrStepCount : 32), 0.0f, 0.0f);

		if (m_cb.ssr)
		{
			m_context->updateSubresource(m_cb.ssr, &cbSSR, sizeof(cbSSR));
			m_context->setConstantBufferPS(DF_SLOT_CB_SSR, m_cb.ssr);
		}
		if (m_cb.view)
		{
			m_context->setConstantBufferPS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		}

		// Slot 0: Scene color buffer to reflect (using previous frame HDR history for temporal stability)
		auto colorSource = m_targets.prevHdrTexture ? m_targets.prevHdrTexture : m_targets.hdrTexture;
		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, colorSource);
		// Slot 9: Reversed-Z Scene Depth
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		// Slot 15: Normal + Roughness
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_targets.normalRoughnessTexture);
		// Slot 16: Albedo + Metallic
		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO_METALLIC, m_targets.albedoMetallicTexture);
		// Slot 21: Screen-space Velocity for motion reprojection
		if (m_targets.velocityTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_VELOCITY, m_targets.velocityTexture);

		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO_METALLIC, nullptr);
		if (m_targets.velocityTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_VELOCITY, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

	void SceneRenderer::passSubsurface(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passSubsurface");
		if (!scene.environment.enableSSS || !m_targets.hdrTexture || !m_targets.sssIntermediateTexture ||
			!m_shaders.psSubsurface || !m_targets.depthTexture)
		{
			return;
		}

		rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psSubsurface);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_cb.view) m_context->setConstantBufferPS(DF_SLOT_CB_PER_VIEW, m_cb.view);

		// Pass A: Horizontal blur (direction = 1, 0)
		m_context->setRenderTargets({m_targets.sssIntermediateTexture}, nullptr);
		CBSSS cbSSS{};
		cbSSS.sssParams = math::Vector4(scene.environment.sssRadius > 0.01f ? scene.environment.sssRadius : 1.5f,
			scene.environment.sssMaxDepthDiff > 0.001f ? scene.environment.sssMaxDepthDiff : 0.2f, 0.0f, 0.0f);
		cbSSS.sssDirection = math::Vector4(1.0f, 0.0f, 0.0f, 0.0f);
		if (m_cb.sss)
		{
			m_context->updateSubresource(m_cb.sss, &cbSSS, sizeof(cbSSS));
			m_context->setConstantBufferPS(DF_SLOT_CB_SSS, m_cb.sss);
		}
		m_context->setShaderResourcePS(0, m_targets.hdrTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		if (m_targets.normalRoughnessTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_targets.normalRoughnessTexture);
		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		m_context->setShaderResourcePS(0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		if (m_targets.normalRoughnessTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);

		// Pass B: Vertical blur (direction = 0, 1)
		m_context->setRenderTargets({m_targets.hdrTexture}, nullptr);
		cbSSS.sssDirection = math::Vector4(0.0f, 1.0f, 0.0f, 0.0f);
		if (m_cb.sss)
		{
			m_context->updateSubresource(m_cb.sss, &cbSSS, sizeof(cbSSS));
			m_context->setConstantBufferPS(DF_SLOT_CB_SSS, m_cb.sss);
		}
		m_context->setShaderResourcePS(0, m_targets.sssIntermediateTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		if (m_targets.normalRoughnessTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_targets.normalRoughnessTexture);
		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		m_context->setShaderResourcePS(0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		if (m_targets.normalRoughnessTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

	void SceneRenderer::passVolumetricFog(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passVolumetricFog");
		if (!m_targets.volumetricFogRaw || !m_targets.volumetricFogIntegrated || !m_shaders.csVolumetricFog.isValid() ||
			!m_shaders.csVolumetricFogIntegrate.isValid())
		{
			return;
		}

		if (!scene.environment.enableFog || scene.environment.fogDensity <= 0.0f)
		{
			return;
		}

		uint32_t gridW = 160;
		uint32_t gridH = 90;
		uint32_t gridD = 64;

		// 1. Fill CBVolumetricFog
		CBVolumetricFog cbFog{};
		cbFog.volumeGridSize = math::Vector4(static_cast<float>(gridW), static_cast<float>(gridH),
			static_cast<float>(gridD), 1.0f / 64.0f);
		float historyBlend =
			scene.environment.volumetricFogHistoryBlend > 0.0f ? scene.environment.volumetricFogHistoryBlend : 0.88f;
		cbFog.fogDepths = math::Vector4(0.5f, 65.0f, scene.environment.enableTAA ? historyBlend : 0.0f, 0.0f);
		cbFog.fogParams = math::Vector4(scene.environment.fogDensity,
			scene.environment.fogHeightFalloff > 0.0001f ? scene.environment.fogHeightFalloff : 0.05f,
			scene.environment.fogSunScattering > 0.0f ? scene.environment.fogSunScattering : 1.0f, 0.0f);
		cbFog.prevViewProj = m_temporal.prevViewProjMatrix;

		if (m_cb.frame)
		{
			m_context->setConstantBufferCS(DF_SLOT_CB_PER_FRAME, m_cb.frame);
		}
		if (m_cb.view)
		{
			m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		}
		if (m_cb.pass)
		{
			m_context->setConstantBufferCS(DF_SLOT_CB_PER_PASS, m_cb.pass);
		}
		if (m_cb.shadow)
		{
			m_context->setConstantBufferCS(DF_SLOT_CB_SHADOW, m_cb.shadow);
		}
		if (m_cb.volumetricFog)
		{
			m_context->updateSubresource(m_cb.volumetricFog, &cbFog, sizeof(cbFog));
			m_context->setConstantBufferCS(DF_SLOT_CB_VOLUMETRIC_FOG, m_cb.volumetricFog);
		}

		if (m_lighting.lights) m_context->setShaderResourceBufferCS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);
		if (m_targets.shadowMapTexture)
			m_context->setShaderResourceCS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		if (m_states.samplerLinearClamp) m_context->setSamplerCS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerShadow) m_context->setSamplerCS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);

		auto curHistory = m_targets.volumetricFogHistory[m_targets.volumetricFogHistoryIndex];
		auto prevHistory = m_targets.volumetricFogHistory[1 - m_targets.volumetricFogHistoryIndex];

		m_context->setShaderResourceCS(0, prevHistory ? prevHistory : m_targets.volumetricFogRaw);
		m_context->setUnorderedAccessViewCS(0, curHistory ? curHistory : m_targets.volumetricFogRaw);

		m_shaders.csVolumetricFog.dispatchGroups(*m_context, (gridW + 7) / 8, (gridH + 7) / 8, gridD);

		m_context->setUnorderedAccessViewCS(0, nullptr);
		m_context->setShaderResourceCS(0, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_LIGHTS, nullptr);

		// 2. Integration Pass
		CBVolumetricFogIntegrate cbInt{};
		cbInt.volumeGridSize = math::Vector4(static_cast<float>(gridW), static_cast<float>(gridH),
			static_cast<float>(gridD), 1.0f / 64.0f);
		cbInt.fogDepths = math::Vector4(0.5f, 65.0f, 0.0f, 0.0f);

		if (m_cb.volumetricFogIntegrate)
		{
			m_context->updateSubresource(m_cb.volumetricFogIntegrate, &cbInt, sizeof(cbInt));
			m_context->setConstantBufferCS(0, m_cb.volumetricFogIntegrate);
		}

		m_context->setShaderResourceCS(0, curHistory ? curHistory : m_targets.volumetricFogRaw);
		m_context->setUnorderedAccessViewCS(0, m_targets.volumetricFogIntegrated);

		m_shaders.csVolumetricFogIntegrate.dispatchGroups(*m_context, (gridW + 7) / 8, (gridH + 7) / 8, 1);

		m_context->setUnorderedAccessViewCS(0, nullptr);
		m_context->setShaderResourceCS(0, nullptr);
		m_context->setConstantBufferCS(0, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_FRAME, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_PASS, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_SHADOW, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_VOLUMETRIC_FOG, nullptr);

		m_targets.volumetricFogHistoryIndex = 1 - m_targets.volumetricFogHistoryIndex;
	}
}
