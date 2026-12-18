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

		bool useTessellation = scene.environment.enableTessellation && m_shaders.hsStandard && m_shaders.dsStandard;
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

		m_drawCache.drawItems.clear();

		for (const auto& mesh : scene.meshes)
		{
			if (mesh.layer == RenderLayer::Opaque || mesh.layer == RenderLayer::AlphaTest)
			{
				const GpuMesh& gpu = getOrCreateMesh(mesh.meshPath);
				if (!gpu.vertexBuffer || !gpu.indexBuffer) continue;

				uint32_t totalIdxCount = 0;
				const auto& submeshes =
					selectLodSubmeshes(gpu, mesh.distanceToCamera, scene.environment.meshLodBias, totalIdxCount);

				if (!submeshes.empty())
				{
					math::Matrix worldViewProj = mesh.world * scene.camera.viewProjMatrix;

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
							math::Vector4 p(corners[i].x, corners[i].y, corners[i].z, 1.0f);
							math::Vector4 clip = math::Vector4::Transform(p, worldViewProj);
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

						const bool hasMeshOverride = !mesh.materialPath.empty() &&
													 mesh.materialPath != "/engine/Content/Default.mat" &&
													 mesh.materialPath != "Default.mat";
						Material* mat =
							hasMeshOverride
								? (mesh.material ? mesh.material.get() : getOrCreateMaterial(mesh.materialPath).get())
								: (sub.resolvedDefaultMaterial ? sub.resolvedDefaultMaterial : mesh.material.get());

						RenderLayer subLayer = sub.isAlphaCutout ? RenderLayer::AlphaTest : mesh.layer;

						DrawItem item{};
						item.shaderVariantId = 0;
						item.materialId = mat ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mat) & 0xFFFF) : 0;
						item.meshId =
							static_cast<uint32_t>(reinterpret_cast<uintptr_t>(gpu.vertexBuffer.get()) & 0xFFFF);
						item.indexCount = sub.indexCount;
						item.startIndexLocation = sub.startIndexLocation;
						item.baseVertexLocation = sub.baseVertexLocation;
						item.instanceData.world = mesh.world;
						item.instanceData.invWorld = mesh.world.Invert();
						item.instanceData.entityId = mesh.entityId;
						item.instanceData.lodBlend = 0.0f;
						item.resolvedMesh = &gpu;
						item.resolvedMaterial = mat;
						item.sortKey = DrawItem::makeSortKey(subLayer, item.shaderVariantId, item.materialId,
							item.meshId, mesh.distanceToCamera);

						m_drawCache.drawItems.push_back(item);
					}
				}
				else
				{
					uint32_t idxCount = totalIdxCount > 0 ? totalIdxCount : gpu.indexCount;
					if (idxCount == 0) continue;
					const auto mat = mesh.material ? mesh.material : getOrCreateMaterial(mesh.materialPath);

					DrawItem item{};
					item.shaderVariantId = 0;
					item.materialId = mat ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mat.get()) & 0xFFFF) : 0;
					item.meshId = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(gpu.vertexBuffer.get()) & 0xFFFF);
					item.indexCount = idxCount;
					item.startIndexLocation = 0;
					item.baseVertexLocation = 0;
					item.instanceData.world = mesh.world;
					item.instanceData.invWorld = mesh.world.Invert();
					item.instanceData.entityId = mesh.entityId;
					item.instanceData.lodBlend = 0.0f;
					item.resolvedMesh = &gpu;
					item.resolvedMaterial = mat.get();
					item.sortKey = DrawItem::makeSortKey(mesh.layer, item.shaderVariantId, item.materialId, item.meshId,
						mesh.distanceToCamera);

					m_drawCache.drawItems.push_back(item);
				}
			}
		}

		if (!m_drawCache.drawItems.empty())
		{
			// Sort and batch directly in-place with zero per-frame allocations
			std::sort(m_drawCache.drawItems.begin(), m_drawCache.drawItems.end());

			batchDrawItems(m_drawCache.drawItems, m_drawCache.instances, m_drawCache.batches);
			m_stats.batchCount += static_cast<uint32_t>(m_drawCache.batches.size());
			m_stats.instanceCount += static_cast<uint32_t>(m_drawCache.instances.size());

			if (!m_drawCache.instances.empty() && m_drawCache.gpuInstanceBuffer)
			{
				if (m_drawCache.instances.size() > m_drawCache.gpuInstanceBufferCapacity)
				{
					m_drawCache.gpuInstanceBufferCapacity = static_cast<uint32_t>(m_drawCache.instances.size() * 2);
					rhi::GpuBufferDesc instBufDesc{};
					instBufDesc.size = m_drawCache.gpuInstanceBufferCapacity * sizeof(InstanceData);
					instBufDesc.usage = rhi::BufferUsage::Default;
					instBufDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
					instBufDesc.structureByteStride = sizeof(InstanceData);
					auto instBufRes = m_device.createBuffer(instBufDesc);
					if (instBufRes.isOk()) m_drawCache.gpuInstanceBuffer = *instBufRes;
				}
				m_context->updateSubresource(m_drawCache.gpuInstanceBuffer, m_drawCache.instances.data(),
					m_drawCache.instances.size() * sizeof(InstanceData));
			}

			const rhi::IGpuBuffer* lastVB = nullptr;
			const rhi::IGpuBuffer* lastIB = nullptr;

			for (const auto& batch : m_drawCache.batches)
			{
				const GpuMesh* gpuMesh = batch.resolvedMesh;
				if (!gpuMesh || !gpuMesh->vertexBuffer || !gpuMesh->indexBuffer || batch.indexCount == 0) continue;

				Material* mat = batch.resolvedMaterial;
				if (mat)
				{
					if (mat->isTwoSided() || mat->getCullMode() == rhi::CullMode::None)
					{
						m_context->setRasterizerState(m_states.rsCullNone);
					}
					else
					{
						m_context->setRasterizerState(m_states.rsSolid);
					}

					if (m_cb.material)
					{
						CBPerMaterial matData = mat->getBufferData();
						m_context->updateSubresource(m_cb.material, &matData, sizeof(CBPerMaterial));
						m_context->setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
						m_context->setConstantBufferVS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
						if (useTessellation)
						{
							m_context->setConstantBufferDS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
						}
					}

					auto albedoTex = mat->getAlbedoTexture() ? mat->getAlbedoTexture() : m_defaults.whiteTexture;
					auto normalTex = mat->getNormalTexture() ? mat->getNormalTexture() : m_defaults.flatNormalTexture;
					auto mrTex = mat->getMetallicRoughnessTexture() ? mat->getMetallicRoughnessTexture()
																	: m_defaults.defaultMRTexture;
					auto emissiveTex = mat->getEmissiveTexture() ? mat->getEmissiveTexture() : m_defaults.blackTexture;
					auto occlusionTex =
						mat->getOcclusionTexture() ? mat->getOcclusionTexture() : m_defaults.whiteTexture;
					auto detailTex = mat->getDetailTexture() ? mat->getDetailTexture() : m_defaults.flatNormalTexture;

					if (albedoTex) m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, albedoTex);
					if (normalTex) m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL, normalTex);
					if (mrTex) m_context->setShaderResourcePS(DF_SLOT_TEX_METALLIC_ROUGHNESS, mrTex);
					if (emissiveTex) m_context->setShaderResourcePS(DF_SLOT_TEX_EMISSIVE, emissiveTex);
					if (occlusionTex) m_context->setShaderResourcePS(DF_SLOT_TEX_OCCLUSION, occlusionTex);
					if (detailTex) m_context->setShaderResourcePS(DF_SLOT_TEX_DETAIL, detailTex);
				}
				else
				{
					m_context->setRasterizerState(m_states.rsSolid);
				}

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

				if (!useTessellation && batch.instanceCount > 1 && m_drawCache.gpuInstanceBuffer)
				{
					m_context->setShaderResourceBufferVS(0, m_drawCache.gpuInstanceBuffer);

					CBPerObject obj{};
					const auto& firstInst = m_drawCache.instances[batch.firstInstanceIndex];
					obj.worldMatrix = firstInst.world;
					obj.invWorldMatrix = firstInst.invWorld;
					obj.entityId = firstInst.entityId;
					obj.lodBlend = firstInst.lodBlend;
					obj.useGpuInstanceBuffer = 1;
					obj.firstInstanceOffset = batch.firstInstanceIndex;

					auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
					if (alloc.isValid())
					{
						m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer,
							alloc.firstConstant16, alloc.numConstants16);
					}

					m_context->drawIndexedInstanced(batch.indexCount, batch.instanceCount, batch.startIndexLocation,
						batch.baseVertexLocation, 0);
					m_stats.drawCallCount++;
				}
				else
				{
					m_context->setShaderResourceBufferVS(0, nullptr);
					for (uint32_t i = 0; i < batch.instanceCount; ++i)
					{
						const auto& inst = m_drawCache.instances[batch.firstInstanceIndex + i];

						CBPerObject obj{};
						obj.worldMatrix = inst.world;
						obj.invWorldMatrix = inst.invWorld;
						obj.entityId = inst.entityId;
						obj.lodBlend = inst.lodBlend;
						obj.useGpuInstanceBuffer = 0;
						obj.firstInstanceOffset = 0;

						auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
						if (alloc.isValid())
						{
							m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer,
								alloc.firstConstant16, alloc.numConstants16);
							if (useTessellation)
							{
								m_context->setConstantBufferSubrangeDS(DF_SLOT_CB_PER_OBJECT, alloc.buffer,
									alloc.firstConstant16, alloc.numConstants16);
							}
						}

						m_context->drawIndexed(batch.indexCount, batch.startIndexLocation, batch.baseVertexLocation);
						m_stats.drawCallCount++;
					}
				}
			}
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
