#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

namespace Core::Renderer
{
	void SceneRenderer::passSSAO(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passSSAO");
		bool ssaoEnabled = scene.environment.enableSSAO;
		if (view.overrides.overrideSSAO)
		{
			ssaoEnabled = view.overrides.enableSSAO;
		}
		if (!ssaoEnabled || !m_psSSAO || !m_psSSAOBlur || !m_depthTexture || !m_ssaoRawTexture || !m_ssaoBlurredTexture)
		{
			if (m_ssaoRawTexture) m_context->clearRenderTarget(m_ssaoRawTexture, Color(1.0f, 1.0f, 1.0f, 1.0f));
			if (m_ssaoBlurredTexture) m_context->clearRenderTarget(m_ssaoBlurredTexture, Color(1.0f, 1.0f, 1.0f, 1.0f));
			return;
		}

		uint32_t fullW = m_ssaoRawTexture->getDesc().width;
		uint32_t fullH = m_ssaoRawTexture->getDesc().height;

		RHI::Viewport vp{};
		vp.x = 0.0f;
		vp.y = 0.0f;
		vp.width = static_cast<float>(fullW);
		vp.height = static_cast<float>(fullH);
		vp.minDepth = 0.0f;
		vp.maxDepth = 1.0f;
		m_context->setViewport(vp);

		// Step A: Generate raw SSAO
		m_context->setRenderTargets({ m_ssaoRawTexture }, nullptr);

		m_context->setPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_vsFullscreen);
		m_context->setPixelShader(m_psSSAO);
		if (m_rsSolid) m_context->setRasterizerState(m_rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_depthTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS,
			(scene.environment.renderPipeline == 1 && m_normalRoughnessTexture) ? m_normalRoughnessTexture : nullptr);
		if (m_samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_samplerPointClamp);

		CBSSAO cbSSAO{};
		cbSSAO.radius = scene.environment.ssaoRadius > 0.001f ? scene.environment.ssaoRadius : 0.50f;
		cbSSAO.bias = scene.environment.ssaoBias > 0.0001f ? scene.environment.ssaoBias : 0.025f;
		cbSSAO.intensity = scene.environment.ssaoIntensity > 0.001f ? scene.environment.ssaoIntensity : 1.0f;
		cbSSAO.power = 1.75f;
		cbSSAO.sampleCount = 16;
		cbSSAO.invResolution = Math::Vector2(1.0f / fullW, 1.0f / fullH);

		// Deterministic low-discrepancy 3D tangent-space hemisphere kernel (elevated z >= 0.16 to prevent grazing acne)
		for (uint32_t i = 0; i < 16; ++i)
		{
			float u1 = (static_cast<float>(i) + 0.5f) / 16.0f;
			float angle = static_cast<float>(i) * 2.39996323f; // Golden angle
			float z = 0.16f + 0.84f * u1;
			float rXY = std::sqrt(std::max(0.0f, 1.0f - z * z));
			float scale = 0.12f + 0.88f * (u1 * u1);
			cbSSAO.kernel[i] = Math::Vector4(std::cos(angle) * rXY * scale, std::sin(angle) * rXY * scale, z * scale, 0.0f);
		}

		if (m_cbSSAO)
		{
			m_context->updateSubresource(m_cbSSAO, &cbSSAO, sizeof(cbSSAO));
			m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cbSSAO);
		}

		m_context->draw(3, 0);
		m_drawCallCount++;
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);

		// Step B: Bilateral Blur
		m_context->setRenderTargets({ m_ssaoBlurredTexture }, nullptr);
		m_context->setPixelShader(m_psSSAOBlur);
		m_context->setShaderResourcePS(0, m_ssaoRawTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_depthTexture);
		if (m_normalRoughnessTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_normalRoughnessTexture);
		if (m_samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_samplerLinearClamp);
		if (m_samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_samplerPointClamp);

		struct { Math::Vector2 texelSize; Math::Vector2 pad; } cbBlur{
			Math::Vector2(1.0f / fullW, 1.0f / fullH),
			Math::Vector2(0.0f, 0.0f)
		};
		if (m_cbSSAOBlur)
		{
			m_context->updateSubresource(m_cbSSAOBlur, &cbBlur, sizeof(cbBlur));
			m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cbSSAOBlur);
		}

		m_context->draw(3, 0);
		m_drawCallCount++;

		m_context->setShaderResourcePS(0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);
		m_context->setRenderTargets({}, nullptr);

		// Restore full viewport
		RHI::Viewport fullVp{};
		fullVp.x = 0.0f;
		fullVp.y = 0.0f;
		fullVp.width = static_cast<float>(m_width);
		fullVp.height = static_cast<float>(m_height);
		fullVp.minDepth = 0.0f;
		fullVp.maxDepth = 1.0f;
		m_context->setViewport(fullVp);
	}

	void SceneRenderer::passBloom(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passBloom");
		if (!scene.environment.enableBloom || !m_psBloomPrefilter || !m_psBloomDownsample || !m_psBloomUpsample || !m_bloomDown[0])
		{
			if (m_bloomUp[0]) m_context->clearRenderTarget(m_bloomUp[0], Color(0.0f, 0.0f, 0.0f, 0.0f));
			return;
		}

		m_context->setRenderTargets({}, nullptr);

		m_context->setPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_vsFullscreen);
		if (m_rsSolid) m_context->setRasterizerState(m_rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);
		if (m_samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_samplerLinearClamp);

		CBBloom cbBloom{};
		cbBloom.threshold = scene.environment.bloomThreshold > 0.001f ? scene.environment.bloomThreshold : 1.0f;
		cbBloom.knee = 0.5f;
		cbBloom.scatter = 0.7f;
		cbBloom.intensity = scene.environment.bloomIntensity > 0.0001f ? scene.environment.bloomIntensity : 0.04f;
		cbBloom.tint = Math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);

		// Step A: Prefilter & Downsample Mip 0 from HDR Texture
		{
			uint32_t w = m_bloomDown[0]->getDesc().width;
			uint32_t h = m_bloomDown[0]->getDesc().height;
			RHI::Viewport vp{ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
			m_context->setViewport(vp);

			m_context->setRenderTargets({ m_bloomDown[0] }, nullptr);
			m_context->setPixelShader(m_psBloomPrefilter);
			m_context->setShaderResourcePS(0, m_hdrTexture);

			cbBloom.texelSize = Math::Vector2(1.0f / w, 1.0f / h);
			cbBloom.mipLevel = 0.0f;
			if (m_cbBloom)
			{
				m_context->updateSubresource(m_cbBloom, &cbBloom, sizeof(cbBloom));
				m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cbBloom);
			}

			m_context->draw(3, 0);
			m_drawCallCount++;
			m_context->setShaderResourcePS(0, nullptr);
		}

		// Step B: Downsample Pyramid Mips 1..4
		for (uint32_t i = 1; i < 5; ++i)
		{
			uint32_t w = m_bloomDown[i]->getDesc().width;
			uint32_t h = m_bloomDown[i]->getDesc().height;
			RHI::Viewport vp{ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
			m_context->setViewport(vp);

			m_context->setRenderTargets({ m_bloomDown[i] }, nullptr);
			m_context->setPixelShader(m_psBloomDownsample);
			m_context->setShaderResourcePS(0, m_bloomDown[i - 1]);

			cbBloom.texelSize = Math::Vector2(1.0f / w, 1.0f / h);
			cbBloom.mipLevel = static_cast<float>(i);
			if (m_cbBloom)
			{
				m_context->updateSubresource(m_cbBloom, &cbBloom, sizeof(cbBloom));
				m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cbBloom);
			}

			m_context->draw(3, 0);
			m_drawCallCount++;
			m_context->setShaderResourcePS(0, nullptr);
		}

		// Step C: Upsample Pyramid Mips 3..0
		for (int32_t i = 3; i >= 0; --i)
		{
			uint32_t w = m_bloomUp[i]->getDesc().width;
			uint32_t h = m_bloomUp[i]->getDesc().height;
			RHI::Viewport vp{ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
			m_context->setViewport(vp);

			m_context->setRenderTargets({ m_bloomUp[i] }, nullptr);
			m_context->setPixelShader(m_psBloomUpsample);

			auto lowerMip = (i == 3) ? m_bloomDown[4] : m_bloomUp[i + 1];
			auto currentMip = m_bloomDown[i];
			m_context->setShaderResourcePS(0, lowerMip);
			m_context->setShaderResourcePS(1, currentMip);

			cbBloom.texelSize = Math::Vector2(1.0f / w, 1.0f / h);
			cbBloom.mipLevel = static_cast<float>(i);
			if (m_cbBloom)
			{
				m_context->updateSubresource(m_cbBloom, &cbBloom, sizeof(cbBloom));
				m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cbBloom);
			}

			m_context->draw(3, 0);
			m_drawCallCount++;
			m_context->setShaderResourcePS(0, nullptr);
			m_context->setShaderResourcePS(1, nullptr);
		}

		m_context->setRenderTargets({}, nullptr);

		// Restore full viewport
		RHI::Viewport fullVp{ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
		m_context->setViewport(fullVp);
	}

}
