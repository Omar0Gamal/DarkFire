#include "Engine/Renderer/SceneRenderer.h"
#include <algorithm>

namespace df::renderer
{
	void SceneRenderer::passTonemap(const RenderScene& scene, const RenderView& view,
		const std::shared_ptr<rhi::IGpuTexture>& destination)
	{
		if (!destination) return;
		passLocalExposure(scene);

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {destination};
		m_context->setRenderTargets(std::span(rtvs), nullptr);

		rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(view.width), static_cast<float>(view.height), 0.0f, 1.0f};
		m_context->setViewport(vp);

		auto psToUse = m_shaders.psTonemap;
		if (m_shaders.vsFullscreen && psToUse)
		{
			const TonemapInputFlags flags = bindTonemapInputs(scene, psToUse);
			CBPostProcess cbPP = makeTonemapConstants(scene, view, flags);
			if (m_cb.postProcess)
			{
				m_context->updateSubresource(m_cb.postProcess, &cbPP, sizeof(cbPP));
				m_context->setConstantBufferPS(0, m_cb.postProcess);
			}

			m_context->draw(3, 0);
			m_stats.drawCallCount++;

			unbindTonemapInputs();
		}
		else
		{
			m_context->clearRenderTarget(destination, Color(0.05f, 0.05f, 0.08f, 1.0f));
		}

		m_context->setRenderTargets({}, nullptr);
	}

	// Fullscreen pipeline plus every input the tonemap shader reads: HDR, bloom, SSAO, debug-view G-buffer and DDGI
	// resources, colour LUT, local-exposure pyramid and the GPU auto-exposure buffer.
	SceneRenderer::TonemapInputFlags SceneRenderer::bindTonemapInputs(const RenderScene& scene,
		const std::shared_ptr<rhi::IPixelShader>& psToUse)
	{
		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(psToUse);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		m_context->setShaderResourcePS(0, m_targets.hdrTexture);

		if (m_targets.shadowMapTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		if (m_targets.depthTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);

		// Bind Bloom Texture on slot 10
		auto bloomTex =
			(scene.environment.enableBloom && m_targets.bloomUp[0]) ? m_targets.bloomUp[0] : m_defaults.blackTexture;
		if (bloomTex) m_context->setShaderResourcePS(DF_SLOT_TEX_BLOOM, bloomTex);

		// Bind SSAO Texture on slot 11 (Raw R8 for View 2, blurred otherwise)
		std::shared_ptr<rhi::IGpuTexture> ssaoTex = m_defaults.whiteTexture;
		if (scene.environment.debugView == 2)
		{
			ssaoTex = m_targets.ssaoBlurredTexture
						  ? m_targets.ssaoBlurredTexture
						  : (m_targets.ssaoRawTexture ? m_targets.ssaoRawTexture : m_defaults.whiteTexture);
		}
		else if (scene.environment.enableSSAO && m_targets.ssaoBlurredTexture)
		{
			ssaoTex = m_targets.ssaoBlurredTexture;
		}
		if (ssaoTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, ssaoTex);

		// Bind Debug View & DDGI textures/CBs (slots 15, 16, 20, 21, 24, 26, 27, b1, b8)
		if (m_targets.normalRoughnessTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_targets.normalRoughnessTexture);
		if (m_targets.albedoMetallicTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO_METALLIC, m_targets.albedoMetallicTexture);
		if (m_environment.colorLutTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_COLOR_LUT, m_environment.colorLutTexture);
		if (m_targets.velocityTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_VELOCITY, m_targets.velocityTexture);
		if (m_targets.ssrTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SSR, m_targets.ssrTexture);
		if (m_ddgi.radianceAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, m_ddgi.radianceAtlas);
		if (m_ddgi.depthAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, m_ddgi.depthAtlas);
		if (m_ddgi.probeOffsetsBuffer)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, m_ddgi.probeOffsetsBuffer);
		if (m_cb.view) m_context->setConstantBufferPS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		if (m_cb.ddgi) m_context->setConstantBufferPS(DF_SLOT_CB_DDGI, m_cb.ddgi);

		// Local exposure pyramid: fine (1/16) and coarse (1/64) log-luminance levels on t17/t18
		TonemapInputFlags flags;
		flags.useLocalExposure = scene.environment.localExposure > 0.001f && m_targets.localExposureChain[2] &&
								 m_targets.localExposureChain[4];
		if (flags.useLocalExposure)
		{
			m_context->setShaderResourcePS(17, m_targets.localExposureChain[2]);
			m_context->setShaderResourcePS(18, m_targets.localExposureChain[4]);
		}

		flags.useGpuAutoExposure = scene.environment.enableAutoExposure && m_targets.adaptedLuminance;
		if (flags.useGpuAutoExposure)
		{
			m_context->setShaderResourceBufferPS(2, m_targets.adaptedLuminance);
		}

		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		return flags;
	}

	CBPostProcess SceneRenderer::makeTonemapConstants(const RenderScene& scene, const RenderView& view,
		const TonemapInputFlags& flags)
	{
		CBPostProcess cbPP{};

		float manualExposure = scene.environment.exposure > 0.001f ? scene.environment.exposure : 1.0f;
		m_temporal.adaptedExposure = manualExposure;
		cbPP.exposure = manualExposure;

		cbPP.tonemapper = scene.environment.enableTonemapping ? static_cast<uint32_t>(scene.environment.tonemapper)
															  : static_cast<uint32_t>(TonemapperType::Linear);
		cbPP.contrast = scene.environment.contrast;
		cbPP.saturation = scene.environment.saturation;
		cbPP.vignetteIntensity = scene.environment.vignetteIntensity;
		cbPP.vignetteSmoothness = 0.4f;
		cbPP.bloomIntensity = scene.environment.enableBloom ? scene.environment.bloomIntensity : 0.0f;
		cbPP.debugView = static_cast<uint32_t>(scene.environment.debugView);

		float temp = std::clamp(scene.environment.colorTemperature, -1.0f, 1.0f);
		cbPP.colorFilter = math::Vector4(1.0f + temp * 0.14f, 1.0f + temp * 0.02f, 1.0f - temp * 0.16f, 1.0f);
		cbPP.bloomTint = math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
		cbPP.texelSize = math::Vector2(1.0f / (view.width > 0 ? static_cast<float>(view.width) : 1.0f),
			1.0f / (view.height > 0 ? static_cast<float>(view.height) : 1.0f));
		cbPP.gamma = scene.environment.gamma > 0.1f ? scene.environment.gamma : 2.2f;
		cbPP.pad0 = flags.useGpuAutoExposure ? 1.0f : 0.0f;
		cbPP.localExposure =
			math::Vector4(flags.useLocalExposure ? std::clamp(scene.environment.localExposure, 0.0f, 1.0f) : 0.0f, 3.0f,
				0.0f, 0.0f); // y: stops above surroundings at which shadow lift stops (halo guard)
		return cbPP;
	}

	void SceneRenderer::unbindTonemapInputs()
	{
		m_context->setShaderResourcePS(0, nullptr);
		m_context->setShaderResourceBufferPS(2, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_BLOOM, nullptr);
		m_context->setShaderResourcePS(17, nullptr);
		m_context->setShaderResourcePS(18, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO_METALLIC, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_COLOR_LUT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_VELOCITY, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SSR, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, nullptr);
	}
}
