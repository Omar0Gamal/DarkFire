#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

namespace Core::Renderer
{
	void SceneRenderer::passDepthPrepass(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passDepthPrepass");
		if (!m_depthTexture) return;

		// Reversed-Z: clear depth to 0.0f
		m_context->clearDepthStencil(m_depthTexture, 0.0f, 0);

		// Bind depth-only render target
		m_context->setRenderTargets({}, m_depthTexture);

		m_context->setPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		if (m_inputLayout) m_context->setInputLayout(m_inputLayout);
		if (m_vsStandard) m_context->setVertexShader(m_vsStandard);
		m_context->setPixelShader(nullptr); // Hardware fast depth-only
		if (m_rsSolid) m_context->setRasterizerState(m_rsSolid);
		if (m_dssDepthPrepass) m_context->setDepthStencilState(m_dssDepthPrepass, 0);
		m_context->setBlendState(nullptr);
		if (m_samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_samplerLinearWrap);
		if (m_samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_samplerAnisoWrap);

		for (const auto& mesh : scene.meshes)
		{
			if (mesh.layer != RenderLayer::Opaque && mesh.layer != RenderLayer::AlphaTest) continue;

			const GpuMesh& gpuMesh = getOrCreateMesh(mesh.meshPath);
			if (!gpuMesh.vertexBuffer || !gpuMesh.indexBuffer || gpuMesh.indexCount == 0) continue;

			m_context->setVertexBuffer(0, gpuMesh.vertexBuffer, sizeof(VertexMesh), 0);
			m_context->setIndexBuffer(gpuMesh.indexBuffer, RHI::PixelFormat::R32_UINT, 0);

			CBPerObject obj{};
			obj.worldMatrix = mesh.world;
			obj.invWorldMatrix = mesh.world.Invert();
			obj.entityId = mesh.entityId;

			auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
			if (alloc.isValid())
			{
				m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
					alloc.numConstants16);
			}

			uint32_t totalIdxCount = 0;
			const auto& submeshes =
				selectLodSubmeshes(gpuMesh, mesh.distanceToCamera, scene.environment.meshLodBias, totalIdxCount);

			if (!submeshes.empty())
			{
				Math::Matrix worldViewProj = mesh.world * scene.camera.viewProjMatrix;

				const bool hasMeshOverride = !mesh.materialPath.empty() &&
											 mesh.materialPath != "/engine/Content/Default.mat" &&
											 mesh.materialPath != "Default.mat";

				uint32_t pendingStart = 0, pendingCount = 0;
				int32_t pendingBaseVertex = 0;
				bool pendingTwoSided = false;

				auto flushPendingDraw = [&]()
				{
					if (pendingCount > 0)
					{
						if (pendingTwoSided) m_context->setRasterizerState(m_rsCullNone);
						m_context->drawIndexed(pendingCount, pendingStart, pendingBaseVertex);
						m_drawCallCount++;
						if (pendingTwoSided) m_context->setRasterizerState(m_rsSolid);
						pendingCount = 0;
					}
				};

				for (const auto& sub : submeshes)
				{
					if (sub.indexCount == 0) continue;

					DirectX::XMFLOAT3 corners[8];
					sub.localBounds.GetCorners(corners);
					bool allNegX = true, allPosX = true;
					bool allNegY = true, allPosY = true;
					bool allNegZ = true, allPosZ = true;

					for (int i = 0; i < 8; ++i)
					{
						Math::Vector4 p(corners[i].x, corners[i].y, corners[i].z, 1.0f);
						Math::Vector4 clip = Math::Vector4::Transform(p, worldViewProj);
						if (clip.x >= -clip.w) allNegX = false;
						if (clip.x <= clip.w) allPosX = false;
						if (clip.y >= -clip.w) allNegY = false;
						if (clip.y <= clip.w) allPosY = false;
						if (clip.z >= 0.0f) allNegZ = false;
						if (clip.z <= clip.w) allPosZ = false;
					}

					if (allNegX || allPosX || allNegY || allPosY || allNegZ || allPosZ)
					{
						continue;
					}

					Material* mat =
						hasMeshOverride
							? (mesh.material ? mesh.material.get() : getOrCreateMaterial(mesh.materialPath).get())
							: (sub.resolvedDefaultMaterial ? sub.resolvedDefaultMaterial : mesh.material.get());

					if (sub.isAlphaCutout && m_psDepthCutout)
					{
						flushPendingDraw();

						if (mat)
						{
							if (m_cbMaterial)
							{
								CBPerMaterial matData = mat->getBufferData();
								m_context->updateSubresource(m_cbMaterial, &matData, sizeof(matData));
								m_context->setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, m_cbMaterial);
							}
							auto albedoTex = mat->getAlbedoTexture();
							m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, albedoTex ? albedoTex : m_whiteTexture);
						}
						m_context->setPixelShader(m_psDepthCutout);
						m_context->setRasterizerState(m_rsCullNone);
						m_context->drawIndexed(sub.indexCount, sub.startIndexLocation, sub.baseVertexLocation);
						m_drawCallCount++;
						m_context->setPixelShader(nullptr);
						m_context->setRasterizerState(m_rsSolid);
					}
					else if (!sub.isAlphaCutout)
					{
						bool isTwoSided = mat ? mat->isTwoSided() : sub.isTwoSided;
						if (pendingCount > 0 && pendingTwoSided == isTwoSided &&
							pendingBaseVertex == sub.baseVertexLocation &&
							(pendingStart + pendingCount) == sub.startIndexLocation)
						{
							pendingCount += sub.indexCount;
						}
						else
						{
							flushPendingDraw();
							pendingStart = sub.startIndexLocation;
							pendingCount = sub.indexCount;
							pendingBaseVertex = sub.baseVertexLocation;
							pendingTwoSided = isTwoSided;
						}
					}
				}
				flushPendingDraw();
			}
			else
			{
				m_context->drawIndexed(totalIdxCount > 0 ? totalIdxCount : gpuMesh.indexCount, 0, 0);
				m_drawCallCount++;
			}
		}

		// Terrain depth prepass
		for (const auto& ti : scene.terrains)
		{
			const GpuMesh& gpuMesh = getOrCreateTerrainMesh(ti.component);
			if (!gpuMesh.vertexBuffer || !gpuMesh.indexBuffer || gpuMesh.indexCount == 0) continue;

			m_context->setVertexBuffer(0, gpuMesh.vertexBuffer, sizeof(VertexMesh), 0);
			m_context->setIndexBuffer(gpuMesh.indexBuffer, RHI::PixelFormat::R32_UINT, 0);

			CBPerObject obj{};
			obj.worldMatrix = ti.world;
			obj.invWorldMatrix = ti.world.Invert();
			obj.entityId = ti.entityId;

			auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
			if (alloc.isValid())
			{
				m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
					alloc.numConstants16);
			}

			m_context->drawIndexed(gpuMesh.indexCount, 0, 0);
			m_drawCallCount++;
		}

		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, nullptr);
		m_context->setPixelShader(nullptr);
		m_context->setRasterizerState(m_rsSolid);

		// Unbind DSV so depth can be read as SRV in SSAO
		m_context->setRenderTargets({}, nullptr);

		// Copy depth for contact shadows if enabled
		if (scene.environment.enableContactShadows && m_depthCopyTexture && m_depthTexture)
		{
			auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
			if (nativeCtx)
			{
				auto* dstRes = static_cast<ID3D11Resource*>(m_depthCopyTexture->getNativeHandle());
				auto* srcRes = static_cast<ID3D11Resource*>(m_depthTexture->getNativeHandle());
				if (dstRes && srcRes)
				{
					nativeCtx->CopyResource(dstRes, srcRes);
				}
			}
		}
	}

}
