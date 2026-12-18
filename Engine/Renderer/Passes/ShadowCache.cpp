#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/ClipCulling.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

namespace df::renderer
{
	const std::vector<Submesh>& SceneRenderer::selectLodSubmeshes(const GpuMesh& gpuMesh, float distanceToCamera,
		int32_t lodBias, uint32_t& outTotalIndexCount) const
	{
		if (gpuMesh.lodLevels.empty())
		{
			outTotalIndexCount = gpuMesh.indexCount;
			return gpuMesh.submeshes;
		}

		size_t lodIdx = 0;
		if (lodBias >= 1 && lodBias <= 3)
		{
			lodIdx = static_cast<size_t>(lodBias - 1);
		}
		else
		{
			if (distanceToCamera >= 48.0f) lodIdx = 2;
			else if (distanceToCamera >= 22.0f) lodIdx = 1;
			else lodIdx = 0;
		}

		lodIdx = std::min(lodIdx, gpuMesh.lodLevels.size() - 1);
		outTotalIndexCount = gpuMesh.lodLevels[lodIdx].indexCount;
		return gpuMesh.lodLevels[lodIdx].submeshes;
	}

	void SceneRenderer::executePasses(const RenderScene& scene, const RenderView& view)
	{
		RenderPipelineType pipeType =
			static_cast<RenderPipelineType>(std::clamp<uint32_t>(scene.environment.renderPipeline, 0u, 2u));
		if (pipeType == RenderPipelineType::Custom && m_customPipeline.getPasses().empty())
		{
			pipeType = RenderPipelineType::ForwardPlus;
		}
		getPipeline(pipeType).execute(*this, scene, view);
	}

	void SceneRenderer::renderShadowCasters(const RenderScene& scene, const math::Matrix& vp, uint32_t cascadeIdx)
	{
		// Shadow casters always use full-detail geometry. Picking caster LODs by camera distance or by cascade
		// makes a shadow change shape (pop) whenever its caster crosses an LOD distance or a cascade split.
		(void)cascadeIdx;
		m_drawCache.drawItems.clear();
		collectShadowDrawItems(scene, vp);

		if (!m_drawCache.drawItems.empty())
		{
			std::sort(m_drawCache.drawItems.begin(), m_drawCache.drawItems.end());
			batchDrawItems(m_drawCache.drawItems, m_drawCache.instances, m_drawCache.batches);
			uploadDrawCacheInstances();
			drawShadowBatches();
		}

		drawTerrainGeometry(scene);
	}

	void SceneRenderer::collectShadowDrawItems(const RenderScene& scene, const math::Matrix& vp)
	{
		const int32_t shadowLodBias = 1; // selectLodSubmeshes: bias 1 = LOD0
		for (const auto& mesh : scene.meshes)
		{
			if (!mesh.castShadows) continue;
			if (mesh.layer == RenderLayer::Transparent) continue;

			const GpuMesh& gpuMesh = getOrCreateMesh(mesh.meshPath);
			if (!gpuMesh.vertexBuffer || !gpuMesh.indexBuffer || gpuMesh.indexCount == 0) continue;

			math::Matrix worldLightVP = mesh.world * vp;

			if (gpuMesh.submeshes.size() > 1)
			{
				if (isOutsideClipVolume(gpuMesh.localBounds, worldLightVP)) continue;
			}

			uint32_t lodTotalIdxCount = 0;
			const auto& lodSubmeshes =
				selectLodSubmeshes(gpuMesh, mesh.distanceToCamera, shadowLodBias, lodTotalIdxCount);

			if (!lodSubmeshes.empty())
			{
				addShadowSubmeshItems(mesh, gpuMesh, lodSubmeshes, worldLightVP);
			}
			else
			{
				uint32_t idxCount = lodTotalIdxCount > 0 ? lodTotalIdxCount : gpuMesh.indexCount;
				if (idxCount == 0) continue;
				const auto mat = mesh.material ? mesh.material : getOrCreateMaterial(mesh.materialPath);

				DrawItem item{};
				item.shaderVariantId = (mesh.layer == RenderLayer::AlphaTest) ? 1u : 0u;
				item.materialId = mat ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mat.get()) & 0xFFFF) : 0;
				item.meshId = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(gpuMesh.vertexBuffer.get()) & 0xFFFF);
				item.indexCount = idxCount;
				item.startIndexLocation = 0;
				item.baseVertexLocation = 0;
				item.instanceData.world = mesh.world;
				item.instanceData.invWorld = mesh.world.Invert();
				item.instanceData.entityId = mesh.entityId;
				item.instanceData.lodBlend = 0.0f;
				item.resolvedMesh = &gpuMesh;
				item.resolvedMaterial = mat.get();
				item.sortKey = DrawItem::makeSortKey(mesh.layer, item.shaderVariantId, item.materialId, item.meshId,
					mesh.distanceToCamera);

				m_drawCache.drawItems.push_back(item);
			}
		}
	}

	// One draw item per visible submesh; alpha-cutout submeshes use shader variant 1 (the cutout shadow shader).
	void SceneRenderer::addShadowSubmeshItems(const RenderMeshInstance& mesh, const GpuMesh& gpuMesh,
		const std::vector<Submesh>& lodSubmeshes, const math::Matrix& worldLightVP)
	{
		const bool hasMeshOverride = !mesh.materialPath.empty() && mesh.materialPath != "/engine/Content/Default.mat" &&
									 mesh.materialPath != "Default.mat";

		for (const auto& sub : lodSubmeshes)
		{
			if (sub.indexCount == 0) continue;

			if (isOutsideClipVolume(sub.localBounds, worldLightVP)) continue;

			Material* mat = hasMeshOverride
								? (mesh.material ? mesh.material.get() : getOrCreateMaterial(mesh.materialPath).get())
								: (sub.resolvedDefaultMaterial ? sub.resolvedDefaultMaterial : mesh.material.get());

			RenderLayer subLayer = sub.isAlphaCutout ? RenderLayer::AlphaTest : RenderLayer::Opaque;

			DrawItem item{};
			item.shaderVariantId = sub.isAlphaCutout ? 1u : 0u;
			item.materialId = mat ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mat) & 0xFFFF) : 0;
			item.meshId = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(gpuMesh.vertexBuffer.get()) & 0xFFFF);
			item.indexCount = sub.indexCount;
			item.startIndexLocation = sub.startIndexLocation;
			item.baseVertexLocation = sub.baseVertexLocation;
			item.instanceData.world = mesh.world;
			item.instanceData.invWorld = mesh.world.Invert();
			item.instanceData.entityId = mesh.entityId;
			item.instanceData.lodBlend = 0.0f;
			item.resolvedMesh = &gpuMesh;
			item.resolvedMaterial = mat;
			item.sortKey = DrawItem::makeSortKey(subLayer, item.shaderVariantId, item.materialId, item.meshId,
				mesh.distanceToCamera);

			m_drawCache.drawItems.push_back(item);
		}
	}

	void SceneRenderer::drawShadowBatches()
	{
		const rhi::IGpuBuffer* lastVB = nullptr;
		const rhi::IGpuBuffer* lastIB = nullptr;

		for (const auto& batch : m_drawCache.batches)
		{
			const GpuMesh* gpuMesh = batch.resolvedMesh;
			if (!gpuMesh || !gpuMesh->vertexBuffer || !gpuMesh->indexBuffer || batch.indexCount == 0) continue;

			if (gpuMesh->vertexBuffer.get() != lastVB)
			{
				m_context->setVertexBuffer(0, gpuMesh->vertexBuffer, sizeof(VertexMesh), 0);
				lastVB = gpuMesh->vertexBuffer.get();
			}
			if (gpuMesh->indexBuffer.get() != lastIB)
			{
				m_context->setIndexBuffer(gpuMesh->indexBuffer, rhi::PixelFormat::R32_UINT, 0);
				lastIB = gpuMesh->indexBuffer.get();
			}

			bindShadowBatchState(batch);
			drawBatchGeometry(batch, false);
		}
		m_context->setShaderResourceBufferVS(0, nullptr);
		m_context->setPixelShader(nullptr);
		m_context->setRasterizerState(m_states.rsSolid);
	}

	// Cutout batches bind their material and albedo for the alpha test; thin or two-sided materials disable culling.
	void SceneRenderer::bindShadowBatchState(const BatchedDrawCall& batch)
	{
		Material* mat = batch.resolvedMaterial;
		bool isCutout = (batch.shaderVariantId == 1u) && m_shaders.psShadowCutout;
		if (isCutout)
		{
			if (mat)
			{
				if (m_cb.material)
				{
					CBPerMaterial matData = mat->getBufferData();
					m_context->updateSubresource(m_cb.material, &matData, sizeof(matData));
					m_context->setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
				}
				auto albedoTex = mat->getAlbedoTexture();
				m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, albedoTex ? albedoTex : m_defaults.whiteTexture);
			}
			m_context->setPixelShader(m_shaders.psShadowCutout);
			m_context->setRasterizerState(m_states.rsCullNone);
		}
		else
		{
			m_context->setPixelShader(nullptr);
			// Thin surfaces (cloth, transmissive leaves) block light from both sides. Culling their back faces
			// dropped hanging banners from the shadow map whenever their back faced the sun; up close contact
			// shadows hid it, but at a distance the banner had no shadow at all.
			bool isTwoSided = mat ? (mat->isTwoSided() || mat->getCullMode() == rhi::CullMode::None || mat->isCloth() ||
										mat->isTransmission())
								  : false;
			m_context->setRasterizerState(isTwoSided ? m_states.rsCullNone : m_states.rsSolid);
		}
	}
}
