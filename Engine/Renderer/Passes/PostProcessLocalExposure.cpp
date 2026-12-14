#include "Engine/Renderer/SceneRenderer.h"

namespace Core::Renderer
{
	// Builds the log2-luminance pyramid (1/4 .. 1/64 resolution) that TonemapPS uses for local exposure:
	// large-scale brightness is read from the coarse levels and compressed toward mid-grey, while per-pixel
	// detail (the difference between a pixel and its surroundings) is preserved.
	void SceneRenderer::passLocalExposure(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passLocalExposure");
		if (scene.environment.localExposure <= 0.001f || !m_psLocalExposureLuma || !m_psLocalExposureDown || !m_localExposureChain[0])
		{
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

		for (size_t i = 0; i < m_localExposureChain.size(); ++i)
		{
			const auto& target = m_localExposureChain[i];
			if (!target) break;
			const auto& desc = target->getDesc();
			RHI::Viewport vp{ 0.0f, 0.0f, static_cast<float>(desc.width), static_cast<float>(desc.height), 0.0f, 1.0f };
			m_context->setViewport(vp);
			m_context->setRenderTargets({ target }, nullptr);
			m_context->setPixelShader(i == 0 ? m_psLocalExposureLuma : m_psLocalExposureDown);
			m_context->setShaderResourcePS(0, i == 0 ? m_hdrTexture : m_localExposureChain[i - 1]);
			m_context->draw(3, 0);
			m_drawCallCount++;
			m_context->setShaderResourcePS(0, nullptr);
			m_context->setRenderTargets({}, nullptr);
		}
	}
}
