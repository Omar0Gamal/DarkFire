#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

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
			auto bloomTex = (scene.environment.enableBloom && m_targets.bloomUp[0]) ? m_targets.bloomUp[0]
																					: m_defaults.blackTexture;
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
			if (m_targets.velocityTexture)
				m_context->setShaderResourcePS(DF_SLOT_TEX_VELOCITY, m_targets.velocityTexture);
			if (m_targets.ssrTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SSR, m_targets.ssrTexture);
			if (m_ddgi.radianceAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, m_ddgi.radianceAtlas);
			if (m_ddgi.depthAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, m_ddgi.depthAtlas);
			if (m_ddgi.probeOffsetsBuffer)
				m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, m_ddgi.probeOffsetsBuffer);
			if (m_cb.view) m_context->setConstantBufferPS(DF_SLOT_CB_PER_VIEW, m_cb.view);
			if (m_cb.ddgi) m_context->setConstantBufferPS(DF_SLOT_CB_DDGI, m_cb.ddgi);

			// Local exposure pyramid: fine (1/16) and coarse (1/64) log-luminance levels on t17/t18
			const bool useLocalExposure = scene.environment.localExposure > 0.001f && m_targets.localExposureChain[2] &&
										  m_targets.localExposureChain[4];
			if (useLocalExposure)
			{
				m_context->setShaderResourcePS(17, m_targets.localExposureChain[2]);
				m_context->setShaderResourcePS(18, m_targets.localExposureChain[4]);
			}

			bool useGpuAutoExposure = scene.environment.enableAutoExposure && m_targets.adaptedLuminance;
			if (useGpuAutoExposure)
			{
				m_context->setShaderResourceBufferPS(2, m_targets.adaptedLuminance);
			}

			if (m_states.samplerLinearClamp)
				m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
			if (m_states.samplerPointClamp)
				m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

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
			cbPP.pad0 = useGpuAutoExposure ? 1.0f : 0.0f;
			cbPP.localExposure =
				math::Vector4(useLocalExposure ? std::clamp(scene.environment.localExposure, 0.0f, 1.0f) : 0.0f, 3.0f,
					0.0f, 0.0f); // y: stops above surroundings at which shadow lift stops (halo guard)

			if (m_cb.postProcess)
			{
				m_context->updateSubresource(m_cb.postProcess, &cbPP, sizeof(cbPP));
				m_context->setConstantBufferPS(0, m_cb.postProcess);
			}

			m_context->draw(3, 0);
			m_stats.drawCallCount++;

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
		else
		{
			m_context->clearRenderTarget(destination, Color(0.05f, 0.05f, 0.08f, 1.0f));
		}

		m_context->setRenderTargets({}, nullptr);
	}

	void SceneRenderer::passTAA(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passTAA");
		(void)scene;
		if (!m_temporal.enableTAA || !m_shaders.psTAA || !m_targets.hdrTexture || !m_targets.velocityTexture ||
			!m_targets.depthTexture || !m_targets.taaHistory[0] || !m_targets.taaHistory[1] || !m_shaders.vsFullscreen)
		{
			return;
		}

		uint32_t currentHistIdx = m_targets.taaHistoryIndex;
		uint32_t prevHistIdx = 1 - m_targets.taaHistoryIndex;
		auto currentTarget = m_targets.taaHistory[currentHistIdx];
		auto prevHistory = m_targets.taaHistory[prevHistIdx];

		if (!currentTarget || !prevHistory) return;

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {currentTarget};
		m_context->setRenderTargets(std::span(rtvs), nullptr);

		rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psTAA);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		// Slot 0: Current HDR color
		m_context->setShaderResourcePS(0, m_targets.hdrTexture);
		// Slot 1: Previous history color
		m_context->setShaderResourcePS(1, prevHistory);
		// Slot 2: Screen velocity
		m_context->setShaderResourcePS(2, m_targets.velocityTexture);
		// Slot 3: Reversed-Z Depth
		m_context->setShaderResourcePS(3, m_targets.depthTexture);

		if (m_states.samplerLinearClamp) m_context->setSamplerPS(0, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(1, m_states.samplerPointClamp);

		CBTAA cbTAA{};
		cbTAA.jitterAndBlend = math::Vector4(m_temporal.jitterOffset.x, m_temporal.jitterOffset.y, 0.85f,
			m_temporal.isCameraMoving ? 1.0f : 0.0f);
		cbTAA.resolution = math::Vector4(static_cast<float>(m_width), static_cast<float>(m_height),
			1.0f / (m_width > 0 ? static_cast<float>(m_width) : 1.0f),
			1.0f / (m_height > 0 ? static_cast<float>(m_height) : 1.0f));

		if (m_cb.taa)
		{
			m_context->updateSubresource(m_cb.taa, &cbTAA, sizeof(cbTAA));
			m_context->setConstantBufferPS(0, m_cb.taa);
		}
		if (m_cb.view)
		{
			m_context->setConstantBufferPS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		}

		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		// Unbind textures
		m_context->setShaderResourcePS(0, nullptr);
		m_context->setShaderResourcePS(1, nullptr);
		m_context->setShaderResourcePS(2, nullptr);
		m_context->setShaderResourcePS(3, nullptr);
		m_context->setRenderTargets({}, nullptr);

		// Advance ping-pong history index
		m_targets.taaHistoryIndex = 1 - m_targets.taaHistoryIndex;

		// Copy current resolved history to m_targets.hdrTexture so all downstream passes (Bloom, Tonemap) use the
		// pristine TAA color
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (nativeCtx != nullptr && currentTarget != nullptr && m_targets.hdrTexture != nullptr)
		{
			auto* srcRes = static_cast<ID3D11Resource*>(currentTarget->getNativeHandle());
			auto* dstRes = static_cast<ID3D11Resource*>(m_targets.hdrTexture->getNativeHandle());
			if (srcRes != nullptr && dstRes != nullptr)
			{
				nativeCtx->CopyResource(dstRes, srcRes);
			}
		}
	}

	void SceneRenderer::passFXAA(const RenderScene& scene, const std::shared_ptr<rhi::IGpuTexture>& source,
		const std::shared_ptr<rhi::IGpuTexture>& destination)
	{
		DF_PROFILE_SCOPE("passFXAA");
		if (!source || !destination || !m_shaders.vsFullscreen || !m_shaders.psFXAA) return;

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {destination};
		m_context->setRenderTargets(std::span(rtvs), nullptr);

		rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psFXAA);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		m_context->setShaderResourcePS(0, source);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);

		CBFXAA cbFXAA{};
		cbFXAA.texelSize = math::Vector2(1.0f / m_width, 1.0f / m_height);
		cbFXAA.subpix = scene.environment.fxaaSubpix > 0.001f ? scene.environment.fxaaSubpix : 0.75f;
		cbFXAA.edgeThreshold =
			scene.environment.fxaaEdgeThreshold > 0.001f ? scene.environment.fxaaEdgeThreshold : 0.166f;
		cbFXAA.edgeThresholdMin =
			scene.environment.fxaaEdgeThresholdMin > 0.001f ? scene.environment.fxaaEdgeThresholdMin : 0.0833f;
		cbFXAA.pad = math::Vector3(scene.environment.casSharpening, 0.0f, 0.0f);
		if (m_cb.fxaa)
		{
			m_context->updateSubresource(m_cb.fxaa, &cbFXAA, sizeof(cbFXAA));
			m_context->setConstantBufferPS(0, m_cb.fxaa);
		}

		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		m_context->setShaderResourcePS(0, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

	void SceneRenderer::passPostProcess(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passPostProcess");
		std::shared_ptr<rhi::IGpuTexture> finalTarget = m_targets.finalLdrTexture;
		if (view.targetTexture)
		{
			finalTarget = view.targetTexture;
		}
		else if (view.swapChain)
		{
			finalTarget = view.swapChain->getBackBufferTexture();
		}

		if (!finalTarget) return;
		m_targets.lastFinalTarget = finalTarget;

		m_context->clearRenderTarget(finalTarget, Color(0.05f, 0.05f, 0.08f, 1.0f));

		bool fxaaEnabled = scene.environment.enableFXAA;
		if (m_temporal.enableTAA)
		{
			// Never run FXAA on top of TAA: FXAA destroys resolved subpixel details and turns image to mud
			fxaaEnabled = false;
		}
		if (view.overrides.overrideFXAA)
		{
			fxaaEnabled = view.overrides.enableFXAA;
		}
		if (!m_shaders.psFXAA || !m_targets.ldrIntermediateTexture)
		{
			fxaaEnabled = false;
		}

		auto tonemapDest = fxaaEnabled ? m_targets.ldrIntermediateTexture : finalTarget;
		passTonemap(scene, view, tonemapDest);

		if (fxaaEnabled)
		{
			passFXAA(scene, m_targets.ldrIntermediateTexture, finalTarget);
		}

		// Store completed HDR frame for next frame's temporal SSR raymarching
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (nativeCtx != nullptr && m_targets.prevHdrTexture != nullptr && m_targets.hdrTexture != nullptr)
		{
			auto* srcRes = static_cast<ID3D11Resource*>(m_targets.hdrTexture->getNativeHandle());
			auto* dstRes = static_cast<ID3D11Resource*>(m_targets.prevHdrTexture->getNativeHandle());
			if (srcRes != nullptr && dstRes != nullptr)
			{
				nativeCtx->CopyResource(dstRes, srcRes);
			}
		}
	}

	void SceneRenderer::passMotionBlur(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passMotionBlur");
		if (!scene.environment.enableMotionBlur || !m_targets.motionBlurTexture || !m_targets.tileMaxTexture ||
			!m_targets.neighborMaxTexture || !m_targets.velocityTexture || !m_targets.hdrTexture ||
			!m_shaders.psMotionBlur)
		{
			return;
		}

		uint32_t tileW = m_targets.tileMaxTexture->getDesc().width;
		uint32_t tileH = m_targets.tileMaxTexture->getDesc().height;

		// 1. TileMax reduction pass (20x20 thread group)
		struct
		{
			uint32_t screenW, screenH, tileW, tileH;
		} cbTile{m_width, m_height, tileW, tileH};
		m_shaders.csTileMax.setConstants(*m_context, cbTile);
		m_shaders.csTileMax.setInput(*m_context, 0, m_targets.velocityTexture);
		m_shaders.csTileMax.setOutput(*m_context, 0, m_targets.tileMaxTexture);
		m_shaders.csTileMax.dispatchGroups(*m_context, tileW, tileH, 1);

		m_shaders.csTileMax.setOutput(*m_context, 0, nullptr);
		m_shaders.csTileMax.setInput(*m_context, 0, nullptr);

		// 2. NeighborMax 3x3 filter pass (8x8 thread group)
		struct
		{
			uint32_t tileCountX, tileCountY, pad0, pad1;
		} cbNeighbor{tileW, tileH, 0, 0};
		m_shaders.csNeighborMax.setConstants(*m_context, cbNeighbor);
		m_shaders.csNeighborMax.setInput(*m_context, 0, m_targets.tileMaxTexture);
		m_shaders.csNeighborMax.setOutput(*m_context, 0, m_targets.neighborMaxTexture);
		m_shaders.csNeighborMax.dispatchThreads(*m_context, tileW, tileH, 1, 8, 8, 1);

		m_shaders.csNeighborMax.setOutput(*m_context, 0, nullptr);
		m_shaders.csNeighborMax.setInput(*m_context, 0, nullptr);

		// 3. Motion blur reconstruction pixel shader pass
		m_context->setRenderTargets({m_targets.motionBlurTexture}, nullptr);

		rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psMotionBlur);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, m_targets.hdrTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_VELOCITY, m_targets.velocityTexture);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NEIGHBOR_MAX, m_targets.neighborMaxTexture);

		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

		CBMotionBlur cbMB{};
		cbMB.screenResolution =
			math::Vector4(static_cast<float>(m_width), static_cast<float>(m_height), 1.0f / m_width, 1.0f / m_height);
		cbMB.motionBlurParams = math::Vector4(
			scene.environment.motionBlurShutterAngle > 0.001f ? scene.environment.motionBlurShutterAngle : 0.5f,
			scene.environment.motionBlurMaxRadius > 1.0f ? scene.environment.motionBlurMaxRadius : 32.0f, 0.0f, 1.0f);

		if (m_cb.motionBlur)
		{
			m_context->updateSubresource(m_cb.motionBlur, &cbMB, sizeof(cbMB));
			m_context->setConstantBufferPS(DF_SLOT_CB_MOTION_BLUR, m_cb.motionBlur);
		}

		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_VELOCITY, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_NEIGHBOR_MAX, nullptr);
		m_context->setRenderTargets({}, nullptr);

		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (nativeCtx != nullptr && m_targets.motionBlurTexture != nullptr && m_targets.hdrTexture != nullptr)
		{
			auto* srcRes = static_cast<ID3D11Resource*>(m_targets.motionBlurTexture->getNativeHandle());
			auto* dstRes = static_cast<ID3D11Resource*>(m_targets.hdrTexture->getNativeHandle());
			if (srcRes != nullptr && dstRes != nullptr)
			{
				nativeCtx->CopyResource(dstRes, srcRes);
			}
		}
	}

	void SceneRenderer::passAutoExposure(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passAutoExposure");
		if (!scene.environment.enableAutoExposure || !m_targets.hdrTexture || !m_targets.luminanceHistogram ||
			!m_targets.adaptedLuminance || !m_shaders.csLuminanceHistogram.isValid() ||
			!m_shaders.csLuminanceAverage.isValid())
		{
			return;
		}

		// 1. Clear 64-bin histogram buffer with zeros
		uint32_t zeros[64] = {0};
		m_context->updateSubresource(m_targets.luminanceHistogram, zeros, sizeof(zeros));

		// 2. Dispatch LuminanceHistogramCS
		CBLuminanceHistogram cbHist{};
		cbHist.dimensions = {m_width, m_height, 0, 0};
		float minEV = scene.environment.autoExposureMinEV;
		float maxEV = scene.environment.autoExposureMaxEV;
		if (maxEV - minEV < 0.1f) maxEV = minEV + 1.0f;
		cbHist.evRange = math::Vector4(minEV, maxEV, 1.0f / (maxEV - minEV), 0.0f);

		m_shaders.csLuminanceHistogram.setConstants(*m_context, cbHist);
		m_shaders.csLuminanceHistogram.setInput(*m_context, 0, m_targets.hdrTexture);
		m_shaders.csLuminanceHistogram.setOutputBuffer(*m_context, 0, m_targets.luminanceHistogram);
		m_shaders.csLuminanceHistogram.dispatchThreads(*m_context, m_width, m_height, 1, 16, 16, 1);

		m_shaders.csLuminanceHistogram.setOutputBuffer(*m_context, 0, nullptr);
		m_shaders.csLuminanceHistogram.setInput(*m_context, 0, nullptr);

		// 3. Dispatch LuminanceAverageCS
		CBLuminanceAverage cbAvg{};
		const float minExp = (scene.environment.minExposure > 0.001f) ? scene.environment.minExposure : 0.05f;
		const float maxExp = std::max(scene.environment.maxExposure, minExp);
		cbAvg.evRange = math::Vector4(minEV, maxEV, minExp, maxExp);
		float dt = 0.01666f;
		float speedUp = scene.environment.autoExposureSpeedUp > 0.01f ? scene.environment.autoExposureSpeedUp : 3.0f;
		float speedDown =
			scene.environment.autoExposureSpeedDown > 0.01f ? scene.environment.autoExposureSpeedDown : 1.0f;
		float middleGrey = 0.18f;
		cbAvg.adaptationParams = math::Vector4(dt, speedUp, speedDown, middleGrey);
		cbAvg.pixelCount = {m_width * m_height, 0, 0, 0};

		m_shaders.csLuminanceAverage.setConstants(*m_context, cbAvg);
		m_shaders.csLuminanceAverage.setInputBuffer(*m_context, 0, m_targets.luminanceHistogram);
		m_shaders.csLuminanceAverage.setOutputBuffer(*m_context, 0, m_targets.adaptedLuminance);
		m_shaders.csLuminanceAverage.dispatchGroups(*m_context, 1, 1, 1);

		m_shaders.csLuminanceAverage.setOutputBuffer(*m_context, 0, nullptr);
		m_shaders.csLuminanceAverage.setInputBuffer(*m_context, 0, nullptr);
	}
}
