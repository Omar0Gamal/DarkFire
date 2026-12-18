#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>

namespace df::renderer
{
	void SceneRenderer::passSkybox(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passSkybox");
		if (!m_shaders.vsFullscreen || !m_shaders.psSky || !m_targets.hdrTexture || !m_targets.depthTexture) return;

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {m_targets.hdrTexture, m_targets.entityIdTexture};
		m_context->setRenderTargets(std::span(rtvs), m_targets.depthTexture);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		m_context->setInputLayout(nullptr);
		m_context->setVertexShader(m_shaders.vsFullscreen);
		m_context->setPixelShader(m_shaders.psSky);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		if (m_states.dssSky) m_context->setDepthStencilState(m_states.dssSky, 0);
		m_context->setBlendState(nullptr);

		CBEnvironment envData{};
		envData.skyZenith = scene.environment.skyColor;
		envData.skyHorizon = scene.environment.horizonColor;
		envData.groundColor = scene.environment.groundColor;
		envData.ambientColor = scene.environment.ambientColor;
		envData.skyIntensity = scene.environment.skyIntensity;
		envData.ambientIntensity = scene.environment.skyIntensity;
		envData.skyType = static_cast<uint32_t>(scene.environment.skyType);

		if (scene.environment.skyType == SkyType::SkyboxTexture)
		{
			std::shared_ptr<rhi::IGpuTexture> skyTex = scene.environment.skyboxTexture;
			if (!skyTex && !scene.environment.skyboxTexturePath.empty())
			{
				skyTex = getOrCreateTexture(scene.environment.skyboxTexturePath);
			}
			if (!skyTex)
			{
				skyTex = m_environment.proceduralEnvIBLTexture ? m_environment.proceduralEnvIBLTexture
															   : m_defaults.blackTexture;
			}
			if (skyTex)
			{
				m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);
			}
		}

		// Find first directional light for sun disk
		bool foundDir = false;
		for (const auto& l : scene.lights)
		{
			if (l.type == 0) // Directional
			{
				math::Vector3 sunDir(-l.direction.x, -l.direction.y, -l.direction.z);
				if (sunDir.LengthSquared() < 1e-6f) sunDir = math::Vector3(0.0f, 1.0f, 0.0f);
				else sunDir.Normalize();
				envData.sunDirection = math::Vector4(sunDir.x, sunDir.y, sunDir.z, 1.0f);
				envData.sunColor = math::Vector4(l.color.x, l.color.y, l.color.z, 0.9995f);
				foundDir = true;
				break;
			}
		}
		if (!foundDir)
		{
			envData.sunDirection = math::Vector4(0.0f, 1.0f, 0.0f, 0.0f);
			envData.sunColor = math::Vector4(1.0f, 1.0f, 1.0f, 0.9995f);
		}

		if (m_cb.environment)
		{
			m_context->updateSubresource(m_cb.environment, &envData, sizeof(envData));
			m_context->setConstantBufferPS(DF_SLOT_CB_POST_PROCESS, m_cb.environment);
		}

		m_context->draw(3, 0);
		m_stats.drawCallCount++;

		m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

	void SceneRenderer::passTransparent(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passTransparent");
		m_drawCache.transparentMeshes.clear();
		for (const auto& mesh : scene.meshes)
		{
			const auto mat = mesh.material ? mesh.material : getOrCreateMaterial(mesh.materialPath);
			bool isTransparent =
				(mesh.layer == RenderLayer::Transparent) ||
				(mat && (mat->getBlendMode() == BlendMode::Translucent || mat->getBlendMode() == BlendMode::Additive));
			if (isTransparent)
			{
				m_drawCache.transparentMeshes.push_back(&mesh);
			}
		}

		if (m_drawCache.transparentMeshes.empty() && scene.particles.empty())
		{
			return;
		}

		// Sort back-to-front (farthest first)
		std::sort(m_drawCache.transparentMeshes.begin(), m_drawCache.transparentMeshes.end(),
			[](const RenderMeshInstance* a, const RenderMeshInstance* b)
			{ return a->distanceToCamera > b->distanceToCamera; });

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {m_targets.hdrTexture, m_targets.entityIdTexture};
		m_context->setRenderTargets(std::span(rtvs), m_targets.depthTexture);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		if (m_shaders.inputLayout) m_context->setInputLayout(m_shaders.inputLayout);
		if (m_shaders.vsStandard) m_context->setVertexShader(m_shaders.vsStandard);
		if (m_shaders.psStandard) m_context->setPixelShader(m_shaders.psStandard);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		if (m_states.dssTransparent) m_context->setDepthStencilState(m_states.dssTransparent, 0);

		// Bind Samplers
		if (m_states.samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_states.samplerShadow) m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);

		// Bind Sky / Specular IBL Texture (slot 12)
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
		if (skyTex)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);
		}
		if (m_environment.brdfLutTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, m_environment.brdfLutTexture);
		}

		// Bind default textures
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

		if (m_lighting.lights) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);
		if (m_cb.shadow) m_context->setConstantBufferPS(DF_SLOT_CB_SHADOW, m_cb.shadow);
		if (m_targets.shadowMapTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);

		for (const auto* pMesh : m_drawCache.transparentMeshes)
		{
			const auto& mesh = *pMesh;
			const GpuMesh& gpuMesh = getOrCreateMesh(mesh.meshPath);
			if (!gpuMesh.vertexBuffer || !gpuMesh.indexBuffer || gpuMesh.indexCount == 0) continue;

			const auto mat = mesh.material ? mesh.material : getOrCreateMaterial(mesh.materialPath);
			if (mat)
			{
				if (mat->getBlendMode() == BlendMode::Additive)
				{
					m_context->setBlendState(m_states.bsAdditive);
				}
				else
				{
					m_context->setBlendState(m_states.bsAlphaBlend);
				}

				if (m_cb.material)
				{
					CBPerMaterial matData = mat->getBufferData();
					m_context->updateSubresource(m_cb.material, &matData, sizeof(CBPerMaterial));
					m_context->setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
					m_context->setConstantBufferVS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
				}

				auto albedoTex = mat->getAlbedoTexture() ? mat->getAlbedoTexture() : m_defaults.whiteTexture;
				auto normalTex = mat->getNormalTexture() ? mat->getNormalTexture() : m_defaults.flatNormalTexture;
				auto mrTex = mat->getMetallicRoughnessTexture() ? mat->getMetallicRoughnessTexture()
																: m_defaults.defaultMRTexture;
				auto emissiveTex = mat->getEmissiveTexture() ? mat->getEmissiveTexture() : m_defaults.blackTexture;
				auto occlusionTex = mat->getOcclusionTexture() ? mat->getOcclusionTexture() : m_defaults.whiteTexture;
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
				m_context->setBlendState(m_states.bsAlphaBlend);
			}

			m_context->setVertexBuffer(0, gpuMesh.vertexBuffer, sizeof(VertexMesh), 0);
			m_context->setIndexBuffer(gpuMesh.indexBuffer, rhi::PixelFormat::R32_UINT, 0);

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

			m_context->drawIndexed(gpuMesh.indexCount, 0, 0);
			m_stats.drawCallCount++;
		}

		// Render Camera-Facing Billboard Particles
		if (!scene.particles.empty() && m_defaults.billboardQuadMesh.vertexBuffer)
		{
			math::Vector3 camR(scene.camera.invViewMatrix._11, scene.camera.invViewMatrix._12,
				scene.camera.invViewMatrix._13);
			math::Vector3 camU(scene.camera.invViewMatrix._21, scene.camera.invViewMatrix._22,
				scene.camera.invViewMatrix._23);
			math::Vector3 camF(scene.camera.invViewMatrix._31, scene.camera.invViewMatrix._32,
				scene.camera.invViewMatrix._33);
			if (camR.LengthSquared() > 1e-6f) camR.Normalize();
			if (camU.LengthSquared() > 1e-6f) camU.Normalize();
			if (camF.LengthSquared() > 1e-6f) camF.Normalize();

			m_context->setVertexBuffer(0, m_defaults.billboardQuadMesh.vertexBuffer, sizeof(VertexMesh), 0);
			m_context->setIndexBuffer(m_defaults.billboardQuadMesh.indexBuffer, rhi::PixelFormat::R32_UINT, 0);

			for (const auto& p : scene.particles)
			{
				if (p.blendMode == BlendMode::Additive)
				{
					m_context->setBlendState(m_states.bsAdditive);
				}
				else
				{
					m_context->setBlendState(m_states.bsAlphaBlend);
				}

				auto tex = p.texturePath.empty() ? m_defaults.whiteTexture : getOrCreateTexture(p.texturePath, true);
				m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, tex ? tex : m_defaults.whiteTexture);

				CBPerMaterial pMat{};
				pMat.baseColorFactor = p.color;
				pMat.roughnessFactor = 1.0f;
				pMat.metallicFactor = 0.0f;
				pMat.tilingOffset = math::Vector4(1.0f, 1.0f, 0.0f, 0.0f);
				pMat.emissiveFactor = math::Vector4(p.color.x * 2.0f, p.color.y * 2.0f, p.color.z * 2.0f, 0.0f);
				if (m_cb.material)
				{
					m_context->updateSubresource(m_cb.material, &pMat, sizeof(pMat));
					m_context->setConstantBufferPS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
					m_context->setConstantBufferVS(DF_SLOT_CB_PER_MATERIAL, m_cb.material);
				}

				math::Matrix world = math::Matrix::Identity;
				world._11 = camR.x * p.size;
				world._12 = camR.y * p.size;
				world._13 = camR.z * p.size;
				world._21 = camU.x * p.size;
				world._22 = camU.y * p.size;
				world._23 = camU.z * p.size;
				world._31 = camF.x * p.size;
				world._32 = camF.y * p.size;
				world._33 = camF.z * p.size;
				world._41 = p.position.x;
				world._42 = p.position.y;
				world._43 = p.position.z;

				CBPerObject obj{};
				obj.worldMatrix = world;
				obj.invWorldMatrix = world.Invert();
				obj.entityId = 0;

				auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
				if (alloc.isValid())
				{
					m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
						alloc.numConstants16);
				}

				m_context->drawIndexed(m_defaults.billboardQuadMesh.indexCount, 0, 0);
				m_stats.drawCallCount++;
			}
		}

		m_context->setBlendState(nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}
}
