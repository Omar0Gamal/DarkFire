#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/DebugRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Runtime/EngineContext.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <d3d11.h>

namespace Core::Renderer
{
	const GpuMesh& SceneRenderer::getOrCreateWaterMesh(const Core::WaterComponent& wc)
	{
		uint64_t key = (static_cast<uint64_t>(wc.gridResolution) << 32) ^
					   static_cast<uint64_t>(std::bit_cast<uint32_t>(wc.planeSize));

		auto it = m_waterMeshCache.find(key);
		if (it != m_waterMeshCache.end())
		{
			return it->second;
		}

		MeshData data = CreateSubdividedPlaneMesh(wc.planeSize, wc.gridResolution);
		GpuMesh gpu = createGpuMesh(data);
		auto [insertedIt, inserted] = m_waterMeshCache.emplace(key, std::move(gpu));
		return insertedIt->second;
	}

	void SceneRenderer::passWater(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passWater");
		if (scene.waters.empty() || !m_vsWater || !m_psWater || !m_hdrTexture || !m_depthTexture)
		{
			return;
		}

		// 1. Copy m_hdrTexture to m_refractionHdrCopyTexture for hazard-free seabed refraction
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (nativeCtx && m_refractionHdrCopyTexture && m_hdrTexture)
		{
			auto* dstRes = static_cast<ID3D11Resource*>(m_refractionHdrCopyTexture->getNativeHandle());
			auto* srcRes = static_cast<ID3D11Resource*>(m_hdrTexture->getNativeHandle());
			if (dstRes && srcRes)
			{
				nativeCtx->CopyResource(dstRes, srcRes);
			}
		}

		// 2. Set render target to HDR + entity ID without DSV, so m_depthTexture can be read in PS as SRV (t9)
		std::shared_ptr<RHI::IGpuTexture> rtvs[] = {m_hdrTexture, m_entityIdTexture};
		m_context->setRenderTargets(std::span(rtvs), nullptr);

		RHI::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);

		m_context->setPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		if (m_inputLayout) m_context->setInputLayout(m_inputLayout);
		m_context->setVertexShader(m_vsWater);
		m_context->setPixelShader(m_psWater);
		if (m_rsSolid) m_context->setRasterizerState(m_rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		if (m_refractionHdrCopyTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, m_refractionHdrCopyTexture);
		}
		else
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, m_whiteTexture);
		}
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_depthTexture);

		// Bind Sky / Specular IBL Texture (slot 12)
		std::shared_ptr<RHI::IGpuTexture> skyTex = scene.environment.skyboxTexture;
		if (!skyTex && !scene.environment.skyboxTexturePath.empty())
		{
			skyTex = getOrCreateTexture(scene.environment.skyboxTexturePath);
		}
		if (!skyTex) skyTex = m_proceduralEnvIBLTexture ? m_proceduralEnvIBLTexture : m_blackTexture;
		if (skyTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);
		if (m_brdfLutTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, m_brdfLutTexture);
		if (m_bufLights) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, m_bufLights);
		if (m_bufClusterGrid) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_bufClusterGrid);
		if (m_bufClusterLightIndices)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_bufClusterLightIndices);
		if (m_shadowMapTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_shadowMapTexture);
		if (m_volumetricFogIntegrated)
			m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, m_volumetricFogIntegrated);
		if (m_cbShadow) m_context->setConstantBufferPS(DF_SLOT_CB_SHADOW, m_cbShadow);

		if (m_samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_samplerLinearClamp);
		if (m_samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_samplerPointClamp);
		if (m_samplerShadow) m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_samplerShadow);

		for (const auto& wi : scene.waters)
		{
			const GpuMesh& gpuMesh = getOrCreateWaterMesh(wi.component);
			if (!gpuMesh.vertexBuffer || !gpuMesh.indexBuffer || gpuMesh.indexCount == 0) continue;

			CBWater cb{};
			cb.waveParams = Math::Vector4(wi.component.waveAmplitude, wi.component.waveFrequency,
				wi.component.waveSpeed, wi.component.waveSteepness);
			cb.shallowColor = Math::Vector4(wi.component.shallowColor.R(), wi.component.shallowColor.G(),
				wi.component.shallowColor.B(), wi.component.shallowColor.A());
			cb.deepColor = Math::Vector4(wi.component.deepColor.R(), wi.component.deepColor.G(),
				wi.component.deepColor.B(), wi.component.deepColor.A());
			cb.foamColor = Math::Vector4(wi.component.foamColor.R(), wi.component.foamColor.G(),
				wi.component.foamColor.B(), wi.component.foamColor.A());
			cb.opticalParams = Math::Vector4(wi.component.depthAbsorption, wi.component.foamDepthThreshold,
				wi.component.refractionStrength, wi.component.causticsIntensity);
			cb.waterExtra = Math::Vector4(wi.component.waterLevel, wi.component.planeSize, wi.component.sssIntensity,
				wi.component.jacobianThreshold);
			cb.sssColor = Math::Vector4(wi.component.sssColor.R(), wi.component.sssColor.G(), wi.component.sssColor.B(),
				wi.component.windAngle);

			if (m_cbWater)
			{
				m_context->updateSubresource(m_cbWater, &cb, sizeof(cb));
				m_context->setConstantBufferVS(DF_SLOT_CB_WATER, m_cbWater);
				m_context->setConstantBufferPS(DF_SLOT_CB_WATER, m_cbWater);
			}

			CBPerObject obj{};
			obj.worldMatrix = wi.world;
			obj.invWorldMatrix = wi.world.Invert();
			obj.entityId = wi.entityId;

			auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
			if (alloc.isValid())
			{
				m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
					alloc.numConstants16);
			}

			m_context->setVertexBuffer(0, gpuMesh.vertexBuffer, sizeof(VertexMesh), 0);
			m_context->setIndexBuffer(gpuMesh.indexBuffer, RHI::PixelFormat::R32_UINT, 0);

			m_context->drawIndexed(gpuMesh.indexCount, 0, 0);
			m_drawCallCount++;
		}

		m_context->setShaderResourcePS(DF_SLOT_TEX_CUSTOM0, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		if (m_shadowMapTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		if (m_volumetricFogIntegrated) m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

	void SceneRenderer::passDebugLines([[maybe_unused]] const RenderScene& scene,
		[[maybe_unused]] const RenderView& view)
	{
		const auto& vertices = DebugRenderer::getVertices();
		if (vertices.empty() || !m_vsDebugLine || !m_psDebugLine || !m_hdrTexture)
		{
			DebugRenderer::clear();
			return;
		}

		uint32_t vertexCount = static_cast<uint32_t>(vertices.size());
		if (vertexCount > m_vbDebugLinesCapacity || !m_vbDebugLines)
		{
			m_vbDebugLinesCapacity = std::max(vertexCount * 2, 4096u);
			RHI::GpuBufferDesc desc{};
			desc.size = m_vbDebugLinesCapacity * sizeof(DebugVertex);
			desc.usage = RHI::BufferUsage::Dynamic;
			desc.bindFlags = RHI::BufferBindFlags::VertexBuffer;
			auto res = m_device.createBuffer(desc);
			if (res.isOk())
			{
				m_vbDebugLines = *res;
			}
			else
			{
				DebugRenderer::clear();
				return;
			}
		}

		auto mapRes = m_context->map(m_vbDebugLines, true);
		if (mapRes.isOk())
		{
			std::memcpy(mapRes.value(), vertices.data(), vertexCount * sizeof(DebugVertex));
			m_context->unmap(m_vbDebugLines);
		}
		else
		{
			m_context->updateSubresource(m_vbDebugLines, vertices.data(), vertexCount * sizeof(DebugVertex));
		}

		std::shared_ptr<RHI::IGpuTexture> rtvs[] = {m_hdrTexture};
		m_context->setRenderTargets(std::span(rtvs), m_depthTexture);

		RHI::Viewport vp{};
		vp.x = 0.0f;
		vp.y = 0.0f;
		vp.width = static_cast<float>(m_width);
		vp.height = static_cast<float>(m_height);
		vp.minDepth = 0.0f;
		vp.maxDepth = 1.0f;
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(RHI::PrimitiveTopology::LineList);
		if (m_inputLayoutDebugLine) m_context->setInputLayout(m_inputLayoutDebugLine);
		m_context->setVertexShader(m_vsDebugLine);
		m_context->setPixelShader(m_psDebugLine);

		if (m_rsCullNone) m_context->setRasterizerState(m_rsCullNone);
		if (m_dssTransparent) m_context->setDepthStencilState(m_dssTransparent, 0);
		if (m_bsAlphaBlend) m_context->setBlendState(m_bsAlphaBlend);

		if (m_cbView)
		{
			m_context->setConstantBufferVS(DF_SLOT_CB_PER_VIEW, m_cbView);
		}

		m_context->setVertexBuffer(0, m_vbDebugLines, sizeof(DebugVertex), 0);
		m_context->draw(vertexCount, 0);
		m_drawCallCount++;

		m_context->setRenderTargets({}, nullptr);
		DebugRenderer::clear();
	}
}
