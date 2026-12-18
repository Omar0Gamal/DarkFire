#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

namespace df::renderer
{
	void SceneRenderer::passGBuffer(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passGBuffer");
		if (!m_targets.depthTexture || !m_targets.albedoMetallicTexture || !m_targets.normalRoughnessTexture ||
			!m_targets.gbufferEmissiveAOTexture || !m_targets.entityIdTexture || !m_shaders.psGBuffer)
		{
			return;
		}

		clearGBufferTargets(scene);
		const bool useTessellation = bindGBufferPipeline(scene);

		// Same draw list, batching and per-batch material binding as the forward opaque pass.
		collectOpaqueDrawItems(scene);
		if (!m_drawCache.drawItems.empty())
		{
			prepareOpaqueBatches();
			drawOpaqueBatches(useTessellation);
			m_context->setShaderResourceBufferVS(0, nullptr);
		}

		m_context->setHullShader(nullptr);
		m_context->setDomainShader(nullptr);
		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setRenderTargets({}, nullptr);

		if (scene.environment.enableContactShadows && m_targets.depthCopyTexture && m_targets.depthTexture)
		{
			auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
			if (nativeCtx)
			{
				auto* dstRes = static_cast<ID3D11Resource*>(m_targets.depthCopyTexture->getNativeHandle());
				auto* srcRes = static_cast<ID3D11Resource*>(m_targets.depthTexture->getNativeHandle());
				if (dstRes && srcRes)
				{
					nativeCtx->CopyResource(dstRes, srcRes);
				}
			}
		}
	}

	// Clears the G-buffer, depth and HDR targets and binds them with the full-screen viewport.
	void SceneRenderer::clearGBufferTargets(const RenderScene& scene)
	{
		Color envClearColor(scene.environment.ambientColor.x * scene.environment.skyIntensity * 0.35f,
			scene.environment.ambientColor.y * scene.environment.skyIntensity * 0.38f,
			scene.environment.ambientColor.z * scene.environment.skyIntensity * 0.44f, 1.0f);

		m_context->clearDepthStencil(m_targets.depthTexture, 0.0f, 0);
		if (m_targets.hdrTexture) m_context->clearRenderTarget(m_targets.hdrTexture, envClearColor);
		m_context->clearRenderTarget(m_targets.entityIdTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));
		m_context->clearRenderTarget(m_targets.albedoMetallicTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));
		m_context->clearRenderTarget(m_targets.normalRoughnessTexture, Color(0.5f, 0.5f, 1.0f, 0.0f));
		m_context->clearRenderTarget(m_targets.gbufferEmissiveAOTexture, Color(0.0f, 0.0f, 0.0f, 1.0f));
		if (m_targets.velocityTexture)
			m_context->clearRenderTarget(m_targets.velocityTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {m_targets.albedoMetallicTexture, m_targets.normalRoughnessTexture,
			m_targets.gbufferEmissiveAOTexture, m_targets.entityIdTexture, m_targets.velocityTexture};
		m_context->setRenderTargets(std::span(rtvs), m_targets.depthTexture);

		rhi::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);
	}

	// Binds the G-buffer shaders, states, samplers and default material textures. Returns whether tessellation is on.
	bool SceneRenderer::bindGBufferPipeline(const RenderScene& scene)
	{
		const bool useTessellation =
			scene.environment.enableTessellation && m_shaders.hsStandard && m_shaders.dsStandard;
		m_context->setPrimitiveTopology(
			useTessellation ? rhi::PrimitiveTopology::PatchList3ControlPoints : rhi::PrimitiveTopology::TriangleList);
		if (m_shaders.inputLayout) m_context->setInputLayout(m_shaders.inputLayout);
		if (m_shaders.vsStandard) m_context->setVertexShader(m_shaders.vsStandard);
		m_context->setPixelShader(m_shaders.psGBuffer);
		if (useTessellation)
		{
			m_context->setHullShader(m_shaders.hsStandard);
			m_context->setDomainShader(m_shaders.dsStandard);
		}
		else
		{
			m_context->setHullShader(nullptr);
			m_context->setDomainShader(nullptr);
		}

		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		if (m_states.dssOpaque) m_context->setDepthStencilState(m_states.dssOpaque, 0);
		m_context->setBlendState(nullptr);

		if (m_states.samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

		if (m_defaults.whiteTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, m_defaults.whiteTexture);
			m_context->setShaderResourcePS(DF_SLOT_TEX_OCCLUSION, m_defaults.whiteTexture);
		}
		if (m_defaults.flatNormalTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL, m_defaults.flatNormalTexture);
			m_context->setShaderResourcePS(DF_SLOT_TEX_DETAIL, m_defaults.flatNormalTexture);
		}
		if (m_defaults.defaultMRTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_METALLIC_ROUGHNESS, m_defaults.defaultMRTexture);
		if (m_defaults.blackTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_EMISSIVE, m_defaults.blackTexture);
		return useTessellation;
	}

	void SceneRenderer::passDeferredLighting(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passDeferredLighting");
		if (!m_targets.hdrTexture || !m_shaders.vsFullscreen || !m_shaders.psDeferredLighting)
		{
			return;
		}

		m_context->setRenderTargets({m_targets.hdrTexture}, nullptr);

		rhi::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psDeferredLighting);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		if (m_states.samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_states.samplerShadow) m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);

		if (m_targets.depthTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		if (m_targets.albedoMetallicTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO_METALLIC, m_targets.albedoMetallicTexture);
		if (m_targets.normalRoughnessTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_targets.normalRoughnessTexture);
		if (m_targets.gbufferEmissiveAOTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_GBUFFER_EMISSIVE_AO, m_targets.gbufferEmissiveAOTexture);

		bool ssaoActive = scene.environment.enableSSAO && m_targets.ssaoBlurredTexture;
		auto ssaoTex = ssaoActive ? m_targets.ssaoBlurredTexture : m_defaults.whiteTexture;
		if (ssaoTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, ssaoTex);

		if (m_targets.shadowMapTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		if (m_lighting.lights) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);
		if (m_lighting.clusterGrid)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_lighting.clusterGrid);
		if (m_lighting.clusterLightIndices)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_lighting.clusterLightIndices);

		std::shared_ptr<rhi::IGpuTexture> skyTex = scene.environment.skyboxTexture;
		if (!skyTex && !scene.environment.skyboxTexturePath.empty())
		{
			skyTex = getOrCreateTexture(scene.environment.skyboxTexturePath);
		}
		if (!skyTex)
		{
			skyTex =
				m_environment.proceduralEnvIBLTexture ? m_environment.proceduralEnvIBLTexture : m_defaults.blackTexture;
		}
		if (skyTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);

		const bool useExplicitSkyboxIBL =
			m_environment.cachedBakedProbePath.empty() && scene.environment.skyType == SkyType::SkyboxTexture &&
			skyTex != m_environment.proceduralEnvIBLTexture && skyTex != m_defaults.blackTexture;

		auto specProbe =
			useExplicitSkyboxIBL
				? skyTex
				: (m_environment.specularIBLTexture
						  ? m_environment.specularIBLTexture
						  : (m_environment.proceduralEnvIBLTexture ? m_environment.proceduralEnvIBLTexture : skyTex));
		if (specProbe) m_context->setShaderResourcePS(DF_SLOT_TEX_SPECULAR_IBL, specProbe);

		auto irradProbe = useExplicitSkyboxIBL
							  ? skyTex
							  : (m_environment.irradianceIBLTexture ? m_environment.irradianceIBLTexture : specProbe);
		if (irradProbe) m_context->setShaderResourcePS(DF_SLOT_TEX_IRRADIANCE_IBL, irradProbe);

		if (m_environment.brdfLutTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, m_environment.brdfLutTexture);

		// Bind SSR Texture (slot 24) and CBSSR (slot 7)
		if (m_targets.ssrTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SSR, m_targets.ssrTexture);
		if (m_cb.ssr) m_context->setConstantBufferPS(DF_SLOT_CB_SSR, m_cb.ssr);

		// Bind DDGI Irradiance & Depth Atlases (slots 26, 27) and CBDDGI (slot 8)
		if (m_ddgi.radianceAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, m_ddgi.radianceAtlas);
		if (m_ddgi.depthAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, m_ddgi.depthAtlas);
		if (m_ddgi.probeOffsetsBuffer)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, m_ddgi.probeOffsetsBuffer);
		if (m_cb.ddgi) m_context->setConstantBufferPS(DF_SLOT_CB_DDGI, m_cb.ddgi);

		if (m_cb.shadow) m_context->setConstantBufferPS(DF_SLOT_CB_SHADOW, m_cb.shadow);

		if (m_targets.volumetricFogIntegrated)
			m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, m_targets.volumetricFogIntegrated);
		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		if (m_targets.volumetricFogIntegrated) m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO_METALLIC, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_GBUFFER_EMISSIVE_AO, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SPECULAR_IBL, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_IRRADIANCE_IBL, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SSR, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}
}
