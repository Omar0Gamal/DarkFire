#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <d3d11.h>

namespace df::renderer
{
	// Dual-Pipeline (Forward+ & Deferred) OBB Projected Decal Pass
	void SceneRenderer::passDecals(const RenderScene& scene, bool isDeferred)
	{
		DF_PROFILE_SCOPE("passDecals");
		// Early-out if no decals in scene
		if (scene.decals.empty())
		{
			return;
		}

		// Depth buffer check (m_depthSRV / m_targets.depthTexture)
		auto depthTex = m_targets.depthTexture;
		if (!depthTex)
		{
			return;
		}

		// Obtain unit cube mesh [-0.5, 0.5]^3
		const GpuMesh& cubeMesh = getOrCreateMesh("builtin:cube");
		if (!cubeMesh.vertexBuffer || !cubeMesh.indexBuffer || cubeMesh.indexCount == 0)
		{
			return;
		}

		// Select RTV for SV_Target0:
		// Deferred: m_gbufferAlbedoRTV (m_targets.albedoMetallicTexture)
		// Forward+: m_hdrSceneRTV (m_targets.hdrTexture)
		auto targetRTV = isDeferred ? m_targets.albedoMetallicTexture : m_targets.hdrTexture;
		if (!targetRTV)
		{
			return;
		}

		// Bind single target with nullptr DSV so depthSRV can be bound to PS slot 8 without D3D11 resource hazard
		m_context->setRenderTargets({targetRTV}, nullptr);

		rhi::Viewport vp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(vp);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		if (m_shaders.inputLayout) m_context->setInputLayout(m_shaders.inputLayout);
		if (m_shaders.vsDecal) m_context->setVertexShader(m_shaders.vsDecal);
		else if (m_shaders.vsStandard) m_context->setVertexShader(m_shaders.vsStandard);
		if (m_shaders.psDecal) m_context->setPixelShader(m_shaders.psDecal);

		// Rasterizer state: cull none allows decals to be projected from inside the box
		if (m_states.rsCullNone) m_context->setRasterizerState(m_states.rsCullNone);
		else if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);

		m_context->setDepthStencilState(nullptr, 0); // No hardware depth test since DSV is nullptr
		// Deferred: albedoMetallic.a is metallic, so keep it (alpha blending would write the decal coverage there and
		// turn decaled dielectrics metallic).
		const auto& decalBlend = (isDeferred && m_states.bsDecalKeepAlpha) ? m_states.bsDecalKeepAlpha
																			 : m_states.bsAlphaBlend;
		if (decalBlend) m_context->setBlendState(decalBlend);

		if (m_states.samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);

		// Bind depth SRV at PS slot 8
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, depthTex);

		m_context->setVertexBuffer(0, cubeMesh.vertexBuffer, sizeof(VertexMesh), 0);
		m_context->setIndexBuffer(cubeMesh.indexBuffer, rhi::PixelFormat::R32_UINT, 0);

		for (const auto& decal : scene.decals)
		{
			// CBPerObject: worldMatrix = decal.world, normalMatrix = decal.invWorld (shader invWorldMatrix)
			CBPerObject obj{};
			obj.worldMatrix = decal.world;
			obj.invWorldMatrix = decal.invWorld;
			obj.entityId = decal.entityId;

			auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
			if (alloc.isValid())
			{
				m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
					alloc.numConstants16);
				m_context->setConstantBufferSubrangePS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
					alloc.numConstants16);
			}

			// CBPerMaterial: baseColorFactor = decal.color, roughnessFactor = decal.roughness, normalScale =
			// decal.normalStrength
			CBPerMaterial mat{};
			mat.baseColorFactor = decal.color;
			mat.roughnessFactor = decal.roughness;
			mat.normalScale = decal.normalStrength;
			mat.tilingOffset = math::Vector4(1.0f, 1.0f, 0.0f, 0.0f);

			if (m_cb.material)
			{
				m_context->updateSubresource(m_cb.material, &mat, sizeof(mat));
				m_context->setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
			}

			// Bind decal albedo texture or white texture fallback
			auto albedoTex = decal.albedoTexturePath.empty() ? m_defaults.whiteTexture
															 : getOrCreateTexture(decal.albedoTexturePath, true);
			if (!albedoTex) albedoTex = m_defaults.whiteTexture;
			if (albedoTex)
			{
				m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, albedoTex);
			}

			m_context->drawIndexed(cubeMesh.indexCount, 0, 0);
			m_stats.drawCallCount++;
		}

		// Unbind PS slot 8 when done
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
	}
}
