#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

namespace df::renderer
{
	void SceneRenderer::passSSAO(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passSSAO");
		bool ssaoEnabled = scene.environment.enableSSAO;
		if (view.overrides.overrideSSAO)
		{
			ssaoEnabled = view.overrides.enableSSAO;
		}
		if (!ssaoEnabled || !m_shaders.psSSAO || !m_shaders.psSSAOBlur || !m_shaders.psSSAOTemporal ||
			!m_targets.depthTexture || !m_targets.ssaoRawTexture || !m_targets.ssaoBlurredTexture ||
			!m_targets.ssaoHistory[0] || !m_targets.ssaoHistory[1])
		{
			m_targets.ssaoHistoryValid = false;
			if (m_targets.ssaoRawTexture)
				m_context->clearRenderTarget(m_targets.ssaoRawTexture, Color(1.0f, 1.0f, 1.0f, 1.0f));
			if (m_targets.ssaoBlurredTexture)
				m_context->clearRenderTarget(m_targets.ssaoBlurredTexture, Color(1.0f, 1.0f, 1.0f, 1.0f));
			return;
		}

		uint32_t fullW = m_targets.ssaoRawTexture->getDesc().width;
		uint32_t fullH = m_targets.ssaoRawTexture->getDesc().height;

		rhi::Viewport vp{};
		vp.x = 0.0f;
		vp.y = 0.0f;
		vp.width = static_cast<float>(fullW);
		vp.height = static_cast<float>(fullH);
		vp.minDepth = 0.0f;
		vp.maxDepth = 1.0f;
		m_context->setViewport(vp);

		// Step A: Generate raw SSAO
		m_context->setRenderTargets({m_targets.ssaoRawTexture}, nullptr);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psSSAO);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS,
			(scene.environment.renderPipeline == 1 && m_targets.normalRoughnessTexture)
				? m_targets.normalRoughnessTexture
				: nullptr);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

		CBSSAO cbSSAO{};
		cbSSAO.radius = scene.environment.ssaoRadius > 0.001f ? scene.environment.ssaoRadius : 0.50f;
		cbSSAO.bias = scene.environment.ssaoBias > 0.0001f ? scene.environment.ssaoBias : 0.025f;
		cbSSAO.intensity = scene.environment.ssaoIntensity > 0.001f ? scene.environment.ssaoIntensity : 1.0f;
		cbSSAO.power = 1.0f;     // GTAO output is already cosine-weighted visibility
		cbSSAO.sampleCount = 16; // GTAO: 2 slices x 4 steps x 2 directions (kernel[] is unused)
		cbSSAO.invResolution = math::Vector2(1.0f / fullW, 1.0f / fullH);
		cbSSAO.frameIndex = m_temporal.frameIndex;

		if (m_cb.ssao)
		{
			m_context->updateSubresource(m_cb.ssao, &cbSSAO, sizeof(cbSSAO));
			m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cb.ssao);
		}

		m_context->draw(3, 0);
		m_stats.drawCallCount++;
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);

		const auto& accumulated = accumulateSSAO(fullW, fullH);

		// Step C: Bilateral Blur of the accumulated AO
		m_context->setRenderTargets({m_targets.ssaoBlurredTexture}, nullptr);
		m_context->setPixelShader(m_shaders.psSSAOBlur);
		m_context->setShaderResourcePS(0, accumulated);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		if (m_targets.normalRoughnessTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_targets.normalRoughnessTexture);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

		struct
		{
			math::Vector2 texelSize;
			math::Vector2 pad;
		} cbBlur{math::Vector2(1.0f / fullW, 1.0f / fullH), math::Vector2(0.0f, 0.0f)};
		if (m_cb.ssaoBlur)
		{
			m_context->updateSubresource(m_cb.ssaoBlur, &cbBlur, sizeof(cbBlur));
			m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cb.ssaoBlur);
		}

		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		m_context->setShaderResourcePS(0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, nullptr);
		m_context->setRenderTargets({}, nullptr);

		// Restore full viewport
		rhi::Viewport fullVp{};
		fullVp.x = 0.0f;
		fullVp.y = 0.0f;
		fullVp.width = static_cast<float>(m_width);
		fullVp.height = static_cast<float>(m_height);
		fullVp.minDepth = 0.0f;
		fullVp.maxDepth = 1.0f;
		m_context->setViewport(fullVp);
	}

	// Step B: blends this frame's raw GTAO into the reprojected history (see SSAOTemporalPS.hlsl) and returns
	// the texture holding the result.
	const TexturePtr& SceneRenderer::accumulateSSAO(uint32_t width, uint32_t height)
	{
		const uint32_t cur = m_targets.ssaoHistoryIndex;
		const uint32_t prev = cur ^ 1u;
		m_context->setRenderTargets({m_targets.ssaoHistory[cur]}, nullptr);
		m_context->setPixelShader(m_shaders.psSSAOTemporal);
		m_context->setShaderResourcePS(0, m_targets.ssaoRawTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, m_targets.ssaoHistory[prev]);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

		// Steady-state blend 0.05: roughly the last 40 frames (~80 slice directions). New pixels average faster.
		struct
		{
			math::Vector2 texelSize;
			float blendNew;
			float historyValid;
		} cbTemporal{math::Vector2(1.0f / width, 1.0f / height), 0.05f, m_targets.ssaoHistoryValid ? 1.0f : 0.0f};
		if (m_cb.ssaoBlur)
		{
			m_context->updateSubresource(m_cb.ssaoBlur, &cbTemporal, sizeof(cbTemporal));
			m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cb.ssaoBlur);
		}
		m_context->draw(3, 0);
		m_stats.drawCallCount++;
		m_context->setShaderResourcePS(0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setRenderTargets({}, nullptr);

		m_targets.ssaoHistoryValid = true;
		m_targets.ssaoHistoryIndex = prev;
		return m_targets.ssaoHistory[cur];
	}

	void SceneRenderer::passBloom(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passBloom");
		if (!scene.environment.enableBloom || !m_shaders.psBloomPrefilter || !m_shaders.psBloomDownsample ||
			!m_shaders.psBloomUpsample || !m_targets.bloomDown[0])
		{
			if (m_targets.bloomUp[0]) m_context->clearRenderTarget(m_targets.bloomUp[0], Color(0.0f, 0.0f, 0.0f, 0.0f));
			return;
		}

		m_context->setRenderTargets({}, nullptr);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);

		CBBloom cbBloom{};
		cbBloom.threshold = scene.environment.bloomThreshold > 0.001f ? scene.environment.bloomThreshold : 1.0f;
		cbBloom.knee = 0.5f;
		cbBloom.scatter = 0.7f;
		cbBloom.intensity = scene.environment.bloomIntensity > 0.0001f ? scene.environment.bloomIntensity : 0.04f;
		cbBloom.tint = math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);

		// Step A: Prefilter & Downsample Mip 0 from HDR Texture
		{
			uint32_t w = m_targets.bloomDown[0]->getDesc().width;
			uint32_t h = m_targets.bloomDown[0]->getDesc().height;
			rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
			m_context->setViewport(vp);

			m_context->setRenderTargets({m_targets.bloomDown[0]}, nullptr);
			m_context->setPixelShader(m_shaders.psBloomPrefilter);
			m_context->setShaderResourcePS(0, m_targets.hdrTexture);

			cbBloom.texelSize = math::Vector2(1.0f / w, 1.0f / h);
			cbBloom.mipLevel = 0.0f;
			if (m_cb.bloom)
			{
				m_context->updateSubresource(m_cb.bloom, &cbBloom, sizeof(cbBloom));
				m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cb.bloom);
			}

			m_context->draw(3, 0);
			m_stats.drawCallCount++;
			m_context->setShaderResourcePS(0, nullptr);
		}

		// Step B: Downsample Pyramid Mips 1..4
		for (uint32_t i = 1; i < 5; ++i)
		{
			uint32_t w = m_targets.bloomDown[i]->getDesc().width;
			uint32_t h = m_targets.bloomDown[i]->getDesc().height;
			rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
			m_context->setViewport(vp);

			m_context->setRenderTargets({m_targets.bloomDown[i]}, nullptr);
			m_context->setPixelShader(m_shaders.psBloomDownsample);
			m_context->setShaderResourcePS(0, m_targets.bloomDown[i - 1]);

			cbBloom.texelSize = math::Vector2(1.0f / w, 1.0f / h);
			cbBloom.mipLevel = static_cast<float>(i);
			if (m_cb.bloom)
			{
				m_context->updateSubresource(m_cb.bloom, &cbBloom, sizeof(cbBloom));
				m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cb.bloom);
			}

			m_context->draw(3, 0);
			m_stats.drawCallCount++;
			m_context->setShaderResourcePS(0, nullptr);
		}

		// Step C: Upsample Pyramid Mips 3..0
		for (int32_t i = 3; i >= 0; --i)
		{
			uint32_t w = m_targets.bloomUp[i]->getDesc().width;
			uint32_t h = m_targets.bloomUp[i]->getDesc().height;
			rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
			m_context->setViewport(vp);

			m_context->setRenderTargets({m_targets.bloomUp[i]}, nullptr);
			m_context->setPixelShader(m_shaders.psBloomUpsample);

			auto lowerMip = (i == 3) ? m_targets.bloomDown[4] : m_targets.bloomUp[i + 1];
			auto currentMip = m_targets.bloomDown[i];
			m_context->setShaderResourcePS(0, lowerMip);
			m_context->setShaderResourcePS(1, currentMip);

			cbBloom.texelSize = math::Vector2(1.0f / w, 1.0f / h);
			cbBloom.mipLevel = static_cast<float>(i);
			if (m_cb.bloom)
			{
				m_context->updateSubresource(m_cb.bloom, &cbBloom, sizeof(cbBloom));
				m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cb.bloom);
			}

			m_context->draw(3, 0);
			m_stats.drawCallCount++;
			m_context->setShaderResourcePS(0, nullptr);
			m_context->setShaderResourcePS(1, nullptr);
		}

		m_context->setRenderTargets({}, nullptr);

		// Restore full viewport
		rhi::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);
	}

}
