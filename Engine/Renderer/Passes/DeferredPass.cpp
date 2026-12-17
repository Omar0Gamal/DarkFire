#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

namespace Core::Renderer
{
	void SceneRenderer::passGBuffer(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passGBuffer");
		if (!m_depthTexture || !m_albedoMetallicTexture || !m_normalRoughnessTexture || !m_gbufferEmissiveAOTexture ||
			!m_entityIdTexture || !m_psGBuffer)
		{
			return;
		}

		Color envClearColor(scene.environment.ambientColor.x * scene.environment.skyIntensity * 0.35f,
			scene.environment.ambientColor.y * scene.environment.skyIntensity * 0.38f,
			scene.environment.ambientColor.z * scene.environment.skyIntensity * 0.44f, 1.0f);

		m_context->clearDepthStencil(m_depthTexture, 0.0f, 0);
		if (m_hdrTexture) m_context->clearRenderTarget(m_hdrTexture, envClearColor);
		m_context->clearRenderTarget(m_entityIdTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));
		m_context->clearRenderTarget(m_albedoMetallicTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));
		m_context->clearRenderTarget(m_normalRoughnessTexture, Color(0.5f, 0.5f, 1.0f, 0.0f));
		m_context->clearRenderTarget(m_gbufferEmissiveAOTexture, Color(0.0f, 0.0f, 0.0f, 1.0f));
		if (m_velocityTexture) m_context->clearRenderTarget(m_velocityTexture, Color(0.0f, 0.0f, 0.0f, 0.0f));

		std::shared_ptr<RHI::IGpuTexture> rtvs[] = {m_albedoMetallicTexture, m_normalRoughnessTexture,
			m_gbufferEmissiveAOTexture, m_entityIdTexture, m_velocityTexture};
		m_context->setRenderTargets(std::span(rtvs), m_depthTexture);

		RHI::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);

		bool useTessellation = scene.environment.enableTessellation && m_hsStandard && m_dsStandard;
		m_context->setPrimitiveTopology(
			useTessellation ? RHI::PrimitiveTopology::PatchList3ControlPoints : RHI::PrimitiveTopology::TriangleList);
		if (m_inputLayout) m_context->setInputLayout(m_inputLayout);
		if (m_vsStandard) m_context->setVertexShader(m_vsStandard);
		m_context->setPixelShader(m_psGBuffer);
		if (useTessellation)
		{
			m_context->setHullShader(m_hsStandard);
			m_context->setDomainShader(m_dsStandard);
		}
		else
		{
			m_context->setHullShader(nullptr);
			m_context->setDomainShader(nullptr);
		}

		if (m_rsSolid) m_context->setRasterizerState(m_rsSolid);
		if (m_dssOpaque) m_context->setDepthStencilState(m_dssOpaque, 0);
		m_context->setBlendState(nullptr);

		if (m_samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_samplerLinearWrap);
		if (m_samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_samplerAnisoWrap);
		if (m_samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_samplerLinearClamp);
		if (m_samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_samplerPointClamp);

		if (m_whiteTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, m_whiteTexture);
			m_context->setShaderResourcePS(DF_SLOT_TEX_OCCLUSION, m_whiteTexture);
		}
		if (m_flatNormalTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL, m_flatNormalTexture);
			m_context->setShaderResourcePS(DF_SLOT_TEX_DETAIL, m_flatNormalTexture);
		}
		if (m_defaultMRTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_METALLIC_ROUGHNESS, m_defaultMRTexture);
		if (m_blackTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_EMISSIVE, m_blackTexture);

		m_cachedDrawItems.clear();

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
					Math::Matrix worldViewProj = mesh.world * scene.camera.viewProjMatrix;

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

						m_cachedDrawItems.push_back(item);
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

					m_cachedDrawItems.push_back(item);
				}
			}
		}

		if (!m_cachedDrawItems.empty())
		{
			// Sort and batch directly in-place with zero per-frame allocations
			std::sort(m_cachedDrawItems.begin(), m_cachedDrawItems.end());

			batchDrawItems(m_cachedDrawItems, m_cachedInstances, m_cachedBatches);
			m_batchCount += static_cast<uint32_t>(m_cachedBatches.size());
			m_instanceCount += static_cast<uint32_t>(m_cachedInstances.size());

			if (!m_cachedInstances.empty() && m_gpuInstanceBuffer)
			{
				if (m_cachedInstances.size() > m_gpuInstanceBufferCapacity)
				{
					m_gpuInstanceBufferCapacity = static_cast<uint32_t>(m_cachedInstances.size() * 2);
					RHI::GpuBufferDesc instBufDesc{};
					instBufDesc.size = m_gpuInstanceBufferCapacity * sizeof(InstanceData);
					instBufDesc.usage = RHI::BufferUsage::Default;
					instBufDesc.bindFlags = RHI::BufferBindFlags::ShaderResource;
					instBufDesc.structureByteStride = sizeof(InstanceData);
					auto instBufRes = m_device.createBuffer(instBufDesc);
					if (instBufRes.isOk()) m_gpuInstanceBuffer = *instBufRes;
				}
				m_context->updateSubresource(m_gpuInstanceBuffer, m_cachedInstances.data(),
					m_cachedInstances.size() * sizeof(InstanceData));
			}

			const RHI::IGpuBuffer* lastVB = nullptr;
			const RHI::IGpuBuffer* lastIB = nullptr;

			for (const auto& batch : m_cachedBatches)
			{
				const GpuMesh* gpuMesh = batch.resolvedMesh;
				if (!gpuMesh || !gpuMesh->vertexBuffer || !gpuMesh->indexBuffer || batch.indexCount == 0) continue;

				Material* mat = batch.resolvedMaterial;
				if (mat)
				{
					if (mat->isTwoSided() || mat->getCullMode() == RHI::CullMode::None)
					{
						m_context->setRasterizerState(m_rsCullNone);
					}
					else
					{
						m_context->setRasterizerState(m_rsSolid);
					}

					if (m_cbMaterial)
					{
						CBPerMaterial matData = mat->getBufferData();
						m_context->updateSubresource(m_cbMaterial, &matData, sizeof(CBPerMaterial));
						m_context->setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, m_cbMaterial);
						m_context->setConstantBufferVS(DF_SLOT_CB_PER_MATERIAL, m_cbMaterial);
						if (useTessellation)
						{
							m_context->setConstantBufferDS(DF_SLOT_CB_PER_MATERIAL, m_cbMaterial);
						}
					}

					auto albedoTex = mat->getAlbedoTexture() ? mat->getAlbedoTexture() : m_whiteTexture;
					auto normalTex = mat->getNormalTexture() ? mat->getNormalTexture() : m_flatNormalTexture;
					auto mrTex =
						mat->getMetallicRoughnessTexture() ? mat->getMetallicRoughnessTexture() : m_defaultMRTexture;
					auto emissiveTex = mat->getEmissiveTexture() ? mat->getEmissiveTexture() : m_blackTexture;
					auto occlusionTex = mat->getOcclusionTexture() ? mat->getOcclusionTexture() : m_whiteTexture;
					auto detailTex = mat->getDetailTexture() ? mat->getDetailTexture() : m_flatNormalTexture;

					if (albedoTex) m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, albedoTex);
					if (normalTex) m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL, normalTex);
					if (mrTex) m_context->setShaderResourcePS(DF_SLOT_TEX_METALLIC_ROUGHNESS, mrTex);
					if (emissiveTex) m_context->setShaderResourcePS(DF_SLOT_TEX_EMISSIVE, emissiveTex);
					if (occlusionTex) m_context->setShaderResourcePS(DF_SLOT_TEX_OCCLUSION, occlusionTex);
					if (detailTex) m_context->setShaderResourcePS(DF_SLOT_TEX_DETAIL, detailTex);
				}
				else
				{
					m_context->setRasterizerState(m_rsSolid);
				}

				if (gpuMesh->vertexBuffer.get() != lastVB)
				{
					m_context->setVertexBuffer(0, gpuMesh->vertexBuffer, sizeof(VertexMesh), 0);
					lastVB = gpuMesh->vertexBuffer.get();
				}
				if (gpuMesh->indexBuffer.get() != lastIB)
				{
					m_context->setIndexBuffer(gpuMesh->indexBuffer, RHI::PixelFormat::R32_UINT, 0);
					lastIB = gpuMesh->indexBuffer.get();
				}

				if (!useTessellation && batch.instanceCount > 1 && m_gpuInstanceBuffer)
				{
					m_context->setShaderResourceBufferVS(0, m_gpuInstanceBuffer);

					CBPerObject obj{};
					const auto& firstInst = m_cachedInstances[batch.firstInstanceIndex];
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
					m_drawCallCount++;
				}
				else
				{
					m_context->setShaderResourceBufferVS(0, nullptr);
					for (uint32_t i = 0; i < batch.instanceCount; ++i)
					{
						const auto& inst = m_cachedInstances[batch.firstInstanceIndex + i];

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
						m_drawCallCount++;
					}
				}
			}
			m_context->setShaderResourceBufferVS(0, nullptr);
		}

		m_context->setHullShader(nullptr);
		m_context->setDomainShader(nullptr);
		m_context->setPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		m_context->setRenderTargets({}, nullptr);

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

	void SceneRenderer::passDeferredLighting(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passDeferredLighting");
		if (!m_hdrTexture || !m_vsFullscreen || !m_psDeferredLighting)
		{
			return;
		}

		m_context->setRenderTargets({m_hdrTexture}, nullptr);

		RHI::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);

		m_context->setPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_vsFullscreen);
		m_context->setPixelShader(m_psDeferredLighting);
		if (m_rsSolid) m_context->setRasterizerState(m_rsSolid);
		m_context->setDepthStencilState(nullptr, 0);
		m_context->setBlendState(nullptr);

		if (m_samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_samplerLinearWrap);
		if (m_samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_samplerAnisoWrap);
		if (m_samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_samplerLinearClamp);
		if (m_samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_samplerPointClamp);
		if (m_samplerShadow) m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_samplerShadow);

		if (m_depthTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_depthTexture);
		if (m_albedoMetallicTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO_METALLIC, m_albedoMetallicTexture);
		if (m_normalRoughnessTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_NORMAL_ROUGHNESS, m_normalRoughnessTexture);
		if (m_gbufferEmissiveAOTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_GBUFFER_EMISSIVE_AO, m_gbufferEmissiveAOTexture);

		bool ssaoActive = scene.environment.enableSSAO && m_ssaoBlurredTexture;
		auto ssaoTex = ssaoActive ? m_ssaoBlurredTexture : m_whiteTexture;
		if (ssaoTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, ssaoTex);

		if (m_shadowMapTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_shadowMapTexture);
		if (m_bufLights) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, m_bufLights);
		if (m_bufClusterGrid) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_bufClusterGrid);
		if (m_bufClusterLightIndices)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_bufClusterLightIndices);

		std::shared_ptr<RHI::IGpuTexture> skyTex = scene.environment.skyboxTexture;
		if (!skyTex && !scene.environment.skyboxTexturePath.empty())
		{
			skyTex = getOrCreateTexture(scene.environment.skyboxTexturePath);
		}
		if (!skyTex)
		{
			skyTex = m_proceduralEnvIBLTexture ? m_proceduralEnvIBLTexture : m_blackTexture;
		}
		if (skyTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);

		const bool useExplicitSkyboxIBL = m_cachedBakedProbePath.empty() &&
										  scene.environment.skyType == SkyType::SkyboxTexture &&
										  skyTex != m_proceduralEnvIBLTexture && skyTex != m_blackTexture;

		auto specProbe =
			useExplicitSkyboxIBL
				? skyTex
				: (m_specularIBLTexture ? m_specularIBLTexture
										: (m_proceduralEnvIBLTexture ? m_proceduralEnvIBLTexture : skyTex));
		if (specProbe) m_context->setShaderResourcePS(DF_SLOT_TEX_SPECULAR_IBL, specProbe);

		auto irradProbe = useExplicitSkyboxIBL ? skyTex : (m_irradianceIBLTexture ? m_irradianceIBLTexture : specProbe);
		if (irradProbe) m_context->setShaderResourcePS(DF_SLOT_TEX_IRRADIANCE_IBL, irradProbe);

		if (m_brdfLutTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, m_brdfLutTexture);

		// Bind SSR Texture (slot 24) and CBSSR (slot 7)
		if (m_ssrTexture) m_context->setShaderResourcePS(DF_SLOT_TEX_SSR, m_ssrTexture);
		if (m_cbSSR) m_context->setConstantBufferPS(DF_SLOT_CB_SSR, m_cbSSR);

		// Bind DDGI Irradiance & Depth Atlases (slots 26, 27) and CBDDGI (slot 8)
		if (m_ddgiRadianceAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, m_ddgiRadianceAtlas);
		if (m_ddgiDepthAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, m_ddgiDepthAtlas);
		if (m_bufDDGIProbeOffsets)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, m_bufDDGIProbeOffsets);
		if (m_cbDDGI) m_context->setConstantBufferPS(DF_SLOT_CB_DDGI, m_cbDDGI);

		if (m_cbShadow) m_context->setConstantBufferPS(DF_SLOT_CB_SHADOW, m_cbShadow);

		if (m_volumetricFogIntegrated)
			m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, m_volumetricFogIntegrated);
		m_context->draw(3, 0);
		m_drawCallCount++;

		if (m_volumetricFogIntegrated) m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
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
