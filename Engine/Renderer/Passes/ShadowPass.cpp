#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cmath>
#include <d3d11.h>

namespace df::renderer
{
	void SceneRenderer::passShadows(const RenderScene& scene, const RenderView& view)
	{
		DF_PROFILE_SCOPE("passShadows");
		if (!m_targets.shadowMapTexture || !m_shaders.vsShadow || !m_states.dssShadow)
		{
			return;
		}

		bool shadowsEnabled = scene.environment.enableShadows;
		if (view.overrides.overrideShadows)
		{
			shadowsEnabled = view.overrides.enableShadows;
		}

		bool ssaoEnabled = scene.environment.enableSSAO;
		if (view.overrides.overrideSSAO)
		{
			ssaoEnabled = view.overrides.enableSSAO;
		}
		float ssaoDirectInfluence = ssaoEnabled ? scene.environment.ssaoDirectLightInfluence : 0.0f;

		// 1. Find primary light that casts shadows (directional light first, then spot light)
		const RenderLight* shadowLight = nullptr;
		if (shadowsEnabled)
		{
			for (const auto& l : scene.lights)
			{
				if (l.type == 0 && l.castShadows) // Directional Light
				{
					shadowLight = &l;
					break;
				}
			}
			if (!shadowLight)
			{
				for (const auto& l : scene.lights)
				{
					if (l.type == 2 && l.castShadows) // Spot Light
					{
						shadowLight = &l;
						break;
					}
				}
			}
		}

		math::Matrix lightView = math::Matrix::Identity;
		math::Matrix lightProj = math::Matrix::Identity;
		math::Matrix lightViewProj = math::Matrix::Identity;

		float shadowDist =
			shadowLight ? (shadowLight->type == 2 ? shadowLight->range : shadowLight->shadowDistance) : 60.0f;
		if (shadowDist <= 0.0f) shadowDist = 60.0f;
		float shadowBias = shadowLight ? shadowLight->shadowBias : 0.0015f;
		float shadowNormalBias = shadowLight ? shadowLight->shadowNormalBias : 0.02f;
		float shadowSoftness = shadowLight ? shadowLight->shadowSoftness : 1.0f;

		math::Matrix cascadeMatrices[4] = {};
		float splits[5] = {std::max(scene.camera.nearZ, 0.1f), 0.0f, 0.0f, 0.0f, std::max(shadowDist, 10.0f)};
		bool isMultiCascade = (shadowLight && shadowLight->type == 0);

		if (isMultiCascade) // Directional Light 4-Cascade CSM
		{
			float fNear = splits[0];
			float fFar = splits[4];
			for (int i = 1; i <= 4; ++i)
			{
				float p = static_cast<float>(i) / 4.0f;
				float zLog = fNear * std::pow(fFar / fNear, p);
				float zUni = fNear + (fFar - fNear) * p;
				splits[i] = 0.75f * zLog + 0.25f * zUni;
			}

			math::Vector3 lightDir = shadowLight->direction;
			if (lightDir.LengthSquared() < 1e-4f) lightDir = math::Vector3(0.577f, -0.577f, 0.577f);
			lightDir.Normalize();
			math::Vector3 up = math::Vector3(0.0f, 1.0f, 0.0f);
			if (std::abs(lightDir.Dot(up)) > 0.99f) up = math::Vector3(0.0f, 0.0f, 1.0f);

			float tanHalfFov = std::tan(scene.camera.fov * 0.5f);
			float aspect = static_cast<float>(m_width) / static_cast<float>(std::max(m_height, 1u));
			float cascadeSize =
				(kShadowMapResolution == 4096) ? 1024.0f : static_cast<float>(kShadowMapResolution) * 0.5f;

			for (int c = 0; c < 4; ++c)
			{
				float zNear_c = splits[c];
				float zFar_c = splits[c + 1];

				float xNear = zNear_c * tanHalfFov * aspect;
				float yNear = zNear_c * tanHalfFov;
				float xFar = zFar_c * tanHalfFov * aspect;
				float yFar = zFar_c * tanHalfFov;

				math::Vector3 cornersCS[8] = {math::Vector3(-xNear, -yNear, zNear_c),
					math::Vector3(xNear, -yNear, zNear_c), math::Vector3(xNear, yNear, zNear_c),
					math::Vector3(-xNear, yNear, zNear_c), math::Vector3(-xFar, -yFar, zFar_c),
					math::Vector3(xFar, -yFar, zFar_c), math::Vector3(xFar, yFar, zFar_c),
					math::Vector3(-xFar, yFar, zFar_c)};

				math::Vector3 center(0.0f, 0.0f, 0.0f);
				for (int k = 0; k < 8; ++k)
				{
					center += math::Vector3::Transform(cornersCS[k], scene.camera.invViewMatrix);
				}
				center /= 8.0f;

				float radius = 0.0f;
				for (int k = 0; k < 8; ++k)
				{
					math::Vector3 pWS = math::Vector3::Transform(cornersCS[k], scene.camera.invViewMatrix);
					radius = std::max(radius, (pWS - center).Length());
				}
				radius = std::ceil(radius * 16.0f) / 16.0f;

				// Texel snapping in light projection space
				float texelSize = (radius * 2.0f) / cascadeSize;
				math::Matrix lightViewZero = math::lookAtLH(math::Vector3(0, 0, 0), lightDir, up);
				math::Vector3 centerLS = math::Vector3::Transform(center, lightViewZero);
				centerLS.x = std::floor(centerLS.x / texelSize) * texelSize;
				centerLS.y = std::floor(centerLS.y / texelSize) * texelSize;

				math::Matrix invLightViewZero = lightViewZero.Invert();
				center = math::Vector3::Transform(centerLS, invLightViewZero);

				float casterMargin = 80.0f;
				math::Vector3 eye = center - lightDir * (radius + casterMargin);
				math::Vector3 target = center;
				math::Matrix cView = math::lookAtLH(eye, target, up);
				math::Matrix cProj =
					math::orthographicLH(radius * 2.0f, radius * 2.0f, 0.1f, (radius + casterMargin) * 2.0f);
				cascadeMatrices[c] = cView * cProj;
			}
		}
		else if (shadowLight && shadowLight->type == 2) // Spot Light Shadow Mapping (Perspective)
		{
			math::Vector3 lightDir = shadowLight->direction;
			if (lightDir.LengthSquared() < 1e-4f) lightDir = math::Vector3(0.0f, -1.0f, 0.0f);
			lightDir.Normalize();

			math::Vector3 eye = shadowLight->position;
			math::Vector3 center = shadowLight->position + lightDir * shadowDist;
			math::Vector3 up = math::Vector3(0.0f, 1.0f, 0.0f);
			if (std::abs(lightDir.Dot(up)) > 0.99f) up = math::Vector3(0.0f, 0.0f, 1.0f);

			lightView = math::lookAtLH(eye, center, up);
			float fov = std::clamp(shadowLight->outerConeAngle * 2.0f, 0.1f, 3.1f);
			lightProj = math::perspectiveFovLH(fov, 1.0f, 0.2f, shadowDist);
			lightViewProj = lightView * lightProj;
		}

		// 2. Setup CBShadow constant buffer
		CBShadow cbShadow{};
		if (isMultiCascade)
		{
			cbShadow.lightViewProj = cascadeMatrices[0];
			cbShadow.cascadeViewProj1 = cascadeMatrices[1];
			cbShadow.cascadeViewProj2 = cascadeMatrices[2];
			cbShadow.cascadeViewProj3 = cascadeMatrices[3];
			cbShadow.cascadeSplits = math::Vector4(splits[1], splits[2], splits[3], splits[4]);
			cbShadow.shadowParams = math::Vector4(shadowBias, shadowNormalBias,
				1.0f / static_cast<float>(kShadowMapResolution), shadowSoftness);
			cbShadow.shadowExtra = math::Vector4(1.0f, ssaoDirectInfluence, 1.0f, 4.0f);
		}
		else
		{
			cbShadow.lightViewProj = lightViewProj;
			cbShadow.cascadeViewProj1 = lightViewProj;
			cbShadow.cascadeViewProj2 = lightViewProj;
			cbShadow.cascadeViewProj3 = lightViewProj;
			cbShadow.cascadeSplits =
				math::Vector4(shadowDist * 0.15f, shadowDist * 0.35f, shadowDist * 0.65f, shadowDist);
			cbShadow.shadowParams = math::Vector4(shadowBias, shadowNormalBias,
				1.0f / static_cast<float>(kShadowMapResolution), shadowSoftness);
			cbShadow.shadowExtra = math::Vector4(1.0f, ssaoDirectInfluence, shadowLight ? 1.0f : 0.0f, 1.0f);
		}

		if (m_cb.shadow)
		{
			m_context->updateSubresource(m_cb.shadow, &cbShadow, sizeof(cbShadow));
		}

		if (!shadowLight)
		{
			m_context->clearDepthStencil(m_targets.shadowMapTexture, 1.0f, 0);
			return;
		}

		// Clear shadow map
		m_context->clearDepthStencil(m_targets.shadowMapTexture, 1.0f, 0);
		m_context->setRenderTargets({}, m_targets.shadowMapTexture);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		if (m_shaders.inputLayoutShadow) m_context->setInputLayout(m_shaders.inputLayoutShadow);
		else if (m_shaders.inputLayout) m_context->setInputLayout(m_shaders.inputLayout);

		m_context->setVertexShader(m_shaders.vsShadow);
		m_context->setPixelShader(nullptr);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		if (m_states.dssShadow) m_context->setDepthStencilState(m_states.dssShadow, 0);
		m_context->setBlendState(nullptr);
		if (m_states.samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);

		m_context->setConstantBufferVS(DF_SLOT_CB_SHADOW, m_cb.shadow);

		if (isMultiCascade)
		{
			float cascadeSize =
				(kShadowMapResolution == 4096) ? 1024.0f : static_cast<float>(kShadowMapResolution) * 0.5f;
			for (uint32_t c = 0; c < 4; ++c)
			{
				float vpX = static_cast<float>(c % 2) * cascadeSize;
				float vpY = static_cast<float>(c / 2) * cascadeSize;
				rhi::Viewport cascadeVp{vpX, vpY, cascadeSize, cascadeSize, 0.0f, 1.0f};
				m_context->setViewport(cascadeVp);

				CBShadow cbPass = cbShadow;
				cbPass.lightViewProj = cascadeMatrices[c];
				m_context->updateSubresource(m_cb.shadow, &cbPass, sizeof(cbPass));

				renderShadowCasters(scene, cascadeMatrices[c], c);
			}
			// Restore full multi-cascade buffer
			m_context->updateSubresource(m_cb.shadow, &cbShadow, sizeof(cbShadow));
		}
		else if (shadowLight && shadowLight->type == 0)
		{
			rhi::Viewport shadowVp{0.0f, 0.0f, static_cast<float>(kShadowMapResolution),
				static_cast<float>(kShadowMapResolution), 0.0f, 1.0f};
			m_context->setViewport(shadowVp);
			renderShadowCasters(scene, lightViewProj, 0);
		}

		// Render dynamic Spot & Point lights into Shadow Atlas
		m_shadowAtlasAllocator.reset();
		bool lightsUpdated = false;
		std::array<LightData, 64> lightArray{};

		const auto& sourceLights = m_orderedLights.empty() ? scene.lights : m_orderedLights;
		uint32_t activeLightCount = static_cast<uint32_t>(std::min<size_t>(sourceLights.size(), 64));
		for (uint32_t i = 0; i < activeLightCount; ++i)
		{
			const auto& l = sourceLights[i];
			LightData ld{};
			ld.positionType = math::Vector4(l.position.x, l.position.y, l.position.z, static_cast<float>(l.type));
			ld.directionRange = math::Vector4(l.direction.x, l.direction.y, l.direction.z, l.range);
			ld.colorIntensity = math::Vector4(l.color.x, l.color.y, l.color.z, l.intensity);
			ld.spotAnglesPad = math::Vector4(std::cos(l.innerConeAngle), std::cos(l.outerConeAngle), 0.0f, 0.0f);
			ld.shadowViewProj = math::Matrix::Identity;
			ld.shadowAtlasRect = math::Vector4(0.0f, 0.0f, 0.0f, 0.0f);

			bool isPrimaryDirectional = (isMultiCascade && i == 0 && l.type == 0);
			if (l.castShadows && !isPrimaryDirectional)
			{
				uint32_t outX = 0, outY = 0, outSize = 0;
				math::Vector4 outUV{0.0f, 0.0f, 0.0f, 0.0f};

				if (l.type == 2) // Spot Light
				{
					if (m_shadowAtlasAllocator.allocate(i, 1024, outX, outY, outSize, outUV) ||
						m_shadowAtlasAllocator.allocate(i, 512, outX, outY, outSize, outUV) ||
						m_shadowAtlasAllocator.allocate(i, 256, outX, outY, outSize, outUV))
					{
						math::Vector3 lightDir = l.direction;
						if (lightDir.LengthSquared() < 1e-4f) lightDir = math::Vector3(0.0f, -1.0f, 0.0f);
						lightDir.Normalize();

						math::Vector3 eye = l.position;
						math::Vector3 center = l.position + lightDir * (l.range > 0.0f ? l.range : 25.0f);
						math::Vector3 up = math::Vector3(0.0f, 1.0f, 0.0f);
						if (std::abs(lightDir.Dot(up)) > 0.99f) up = math::Vector3(0.0f, 0.0f, 1.0f);

						math::Matrix sView = math::lookAtLH(eye, center, up);
						float fov = std::clamp(l.outerConeAngle * 2.0f, 0.1f, 3.1f);
						math::Matrix sProj = math::perspectiveFovLH(fov, 1.0f, 0.1f, l.range > 0.0f ? l.range : 25.0f);
						math::Matrix sViewProj = sView * sProj;

						rhi::Viewport spotVp{static_cast<float>(outX), static_cast<float>(outY),
							static_cast<float>(outSize), static_cast<float>(outSize), 0.0f, 1.0f};
						m_context->setViewport(spotVp);

						CBShadow cbSpot = cbShadow;
						cbSpot.lightViewProj = sViewProj;
						m_context->updateSubresource(m_cb.shadow, &cbSpot, sizeof(cbSpot));

						m_context->setVertexShader(m_shaders.vsShadow);
						if (m_shaders.inputLayoutShadow) m_context->setInputLayout(m_shaders.inputLayoutShadow);
						renderShadowCasters(scene, sViewProj, 0);

						ld.spotAnglesPad.z = 1.0f; // has shadow
						ld.shadowViewProj = sViewProj;
						ld.shadowAtlasRect = outUV;
						lightsUpdated = true;
					}
				}
				else if (l.type == 1) // Point Light Dual-Paraboloid
				{
					if (m_shaders.vsShadowParaboloid &&
						(m_shadowAtlasAllocator.allocate(i, 512, outX, outY, outSize, outUV) ||
							m_shadowAtlasAllocator.allocate(i, 256, outX, outY, outSize, outUV)))
					{
						math::Vector3 eye = l.position;
						math::Vector3 center = eye + math::Vector3(0.0f, 0.0f, 1.0f);
						math::Vector3 up = math::Vector3(0.0f, 1.0f, 0.0f);
						math::Matrix pView = math::lookAtLH(eye, center, up);

						float pNear = 0.1f;
						float pFar = l.range > 0.0f ? l.range : 20.0f;
						float halfSlot = static_cast<float>(outSize) * 0.5f;

						// Render Front Hemisphere (zSign = +1.0)
						rhi::Viewport frontVp{static_cast<float>(outX), static_cast<float>(outY), halfSlot,
							static_cast<float>(outSize), 0.0f, 1.0f};
						m_context->setViewport(frontVp);

						CBParaboloidShadow cbPara{};
						cbPara.lightViewMatrix = pView;
						cbPara.paraboloidParams = math::Vector4(pNear, pFar, 1.0f, 0.0f);
						cbPara.atlasViewport = math::Vector4(0.0f, 0.0f, 1.0f, 1.0f);
						if (m_cb.paraboloidShadow)
						{
							m_context->updateSubresource(m_cb.paraboloidShadow, &cbPara, sizeof(cbPara));
							m_context->setConstantBufferVS(0, m_cb.paraboloidShadow);
						}

						m_context->setVertexShader(m_shaders.vsShadowParaboloid);
						if (m_shaders.inputLayoutShadowParaboloid)
							m_context->setInputLayout(m_shaders.inputLayoutShadowParaboloid);
						renderShadowCasters(scene, pView, 0);

						// Render Back Hemisphere (zSign = -1.0)
						rhi::Viewport backVp{static_cast<float>(outX) + halfSlot, static_cast<float>(outY), halfSlot,
							static_cast<float>(outSize), 0.0f, 1.0f};
						m_context->setViewport(backVp);

						cbPara.paraboloidParams.z = -1.0f;
						if (m_cb.paraboloidShadow)
						{
							m_context->updateSubresource(m_cb.paraboloidShadow, &cbPara, sizeof(cbPara));
						}
						renderShadowCasters(scene, pView, 0);

						ld.spotAnglesPad.z = 1.0f; // has shadow
						ld.spotAnglesPad.w = 1.0f; // is point paraboloid
						ld.shadowViewProj = pView;
						ld.shadowAtlasRect = outUV;
						lightsUpdated = true;
					}
				}
			}

			lightArray[i] = ld;
		}

		if (lightsUpdated)
		{
			if (m_cb.shadow)
			{
				m_context->updateSubresource(m_cb.shadow, &cbShadow, sizeof(cbShadow));
			}
			if (m_lighting.lights)
			{
				m_context->updateSubresource(m_lighting.lights, lightArray.data(), sizeof(LightData) * 64);
			}
		}

		m_context->setShaderResourcePS(DF_SLOT_TEX_ALBEDO, nullptr);
		m_context->setPixelShader(nullptr);
		m_context->setRasterizerState(m_states.rsSolid);

		// Unbind DSV so shadow map can be read as SRV in passOpaque
		m_context->setRenderTargets({}, nullptr);

		// Restore full viewport
		rhi::Viewport fullVp{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
		m_context->setViewport(fullVp);
	}
}
