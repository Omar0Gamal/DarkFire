#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/TerrainGenerator.h"
#include "Engine/Core/Scene/TerrainHeightfield.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/EngineContext.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <d3d11.h>

namespace df::renderer
{
	const GpuMesh& SceneRenderer::getOrCreateTerrainMesh(const df::TerrainComponent& tc)
	{
		uint64_t key = (static_cast<uint64_t>(tc.seed) << 32) ^ (static_cast<uint64_t>(tc.resolution) << 16) ^
					   static_cast<uint64_t>(std::bit_cast<uint32_t>(tc.worldSize)) ^
					   (static_cast<uint64_t>(std::bit_cast<uint32_t>(tc.maxHeight)) << 8) ^
					   (static_cast<uint64_t>(tc.isIsland ? 1 : 0) << 48);

		auto it = m_resources.terrainMeshes.find(key);
		if (it != m_resources.terrainMeshes.end())
		{
			return it->second;
		}

		MeshData data = TerrainGenerator::generateTerrainMesh(tc);
		GpuMesh gpu = createGpuMesh(data);
		auto [insertedIt, inserted] = m_resources.terrainMeshes.emplace(key, std::move(gpu));
		return insertedIt->second;
	}

	void SceneRenderer::passTerrain(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passTerrain");
		if (scene.terrains.empty() || !m_shaders.vsTerrain || !m_shaders.psTerrain || !m_targets.depthTexture)
		{
			return;
		}

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {m_targets.hdrTexture, m_targets.entityIdTexture};
		m_context->setRenderTargets(std::span(rtvs), m_targets.depthTexture);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		if (m_shaders.inputLayout) m_context->setInputLayout(m_shaders.inputLayout);
		m_context->setVertexShader(m_shaders.vsTerrain);
		m_context->setPixelShader(m_shaders.psTerrain);
		if (m_states.rsSolid) m_context->setRasterizerState(m_states.rsSolid);
		if (m_states.dssOpaque) m_context->setDepthStencilState(m_states.dssOpaque, 0);
		m_context->setBlendState(nullptr);

		if (m_targets.shadowMapTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		auto ssaoTex = (scene.environment.enableSSAO && m_targets.ssaoBlurredTexture) ? m_targets.ssaoBlurredTexture
																					  : m_defaults.whiteTexture;
		if (ssaoTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, ssaoTex);
		if (m_lighting.lights) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);
		if (m_lighting.clusterGrid)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_lighting.clusterGrid);
		if (m_lighting.clusterLightIndices)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_lighting.clusterLightIndices);
		if (m_targets.volumetricFogIntegrated)
			m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, m_targets.volumetricFogIntegrated);

		// Bind Sky / Specular IBL Texture (slot 12)
		std::shared_ptr<rhi::IGpuTexture> skyTex = scene.environment.skyboxTexture;
		if (!skyTex && !scene.environment.skyboxTexturePath.empty())
		{
			skyTex = getOrCreateTexture(scene.environment.skyboxTexturePath);
		}
		if (!skyTex)
			skyTex =
				m_environment.proceduralEnvIBLTexture ? m_environment.proceduralEnvIBLTexture : m_defaults.blackTexture;
		if (skyTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);
		if (m_environment.brdfLutTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, m_environment.brdfLutTexture);

		if (scene.environment.enableContactShadows && m_targets.depthCopyTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthCopyTexture);
		}

		if (m_states.samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_states.samplerShadow) m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);

		if (m_cb.shadow) m_context->setConstantBufferPS(DF_SLOT_CB_SHADOW, m_cb.shadow);

		for (const auto& ti : scene.terrains)
		{
			const GpuMesh& gpuMesh = getOrCreateTerrainMesh(ti.component);
			if (!gpuMesh.vertexBuffer || !gpuMesh.indexBuffer || gpuMesh.indexCount == 0) continue;

			CBTerrain cbTerrainData{};
			cbTerrainData.heightParams = math::Vector4(ti.component.sandHeight, ti.component.cliffSlopeThreshold,
				ti.component.snowHeight, ti.component.maxHeight);
			cbTerrainData.worldParams = math::Vector4(ti.component.worldSize, ti.component.seaFloorDepth, 1.0f, 0.0f);
			if (m_cb.terrain)
			{
				m_context->updateSubresource(m_cb.terrain, &cbTerrainData, sizeof(cbTerrainData));
				m_context->setConstantBufferVS(DF_SLOT_CB_TERRAIN, m_cb.terrain);
				m_context->setConstantBufferPS(DF_SLOT_CB_TERRAIN, m_cb.terrain);
			}

			m_context->setVertexBuffer(0, gpuMesh.vertexBuffer, sizeof(VertexMesh), 0);
			m_context->setIndexBuffer(gpuMesh.indexBuffer, rhi::PixelFormat::R32_UINT, 0);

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
			m_stats.drawCallCount++;
		}

		m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SPECULAR_IBL, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_IRRADIANCE_IBL, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

	void SceneRenderer::passFoliage(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passFoliage");
		if (scene.foliage.empty() || !m_shaders.vsGrass || !m_shaders.psGrass ||
			!m_resources.grassBladeMesh.vertexBuffer || !m_targets.depthTexture)
		{
			return;
		}

		std::shared_ptr<rhi::IGpuTexture> rtvs[] = {m_targets.hdrTexture, m_targets.entityIdTexture};
		m_context->setRenderTargets(std::span(rtvs), m_targets.depthTexture);

		m_context->setPrimitiveTopology(rhi::PrimitiveTopology::TriangleList);
		if (m_shaders.inputLayout) m_context->setInputLayout(m_shaders.inputLayout);
		m_context->setVertexShader(m_shaders.vsGrass);
		m_context->setPixelShader(m_shaders.psGrass);
		if (m_states.rsCullNone) m_context->setRasterizerState(m_states.rsCullNone);
		if (m_states.dssOpaque) m_context->setDepthStencilState(m_states.dssOpaque, 0);
		m_context->setBlendState(nullptr);

		if (m_targets.shadowMapTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		auto ssaoTex = (scene.environment.enableSSAO && m_targets.ssaoBlurredTexture) ? m_targets.ssaoBlurredTexture
																					  : m_defaults.whiteTexture;
		if (ssaoTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, ssaoTex);
		if (m_lighting.lights) m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);
		if (m_lighting.clusterGrid)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, m_lighting.clusterGrid);
		if (m_lighting.clusterLightIndices)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, m_lighting.clusterLightIndices);
		if (m_targets.volumetricFogIntegrated)
			m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, m_targets.volumetricFogIntegrated);

		// Bind Sky / Specular IBL Texture (slot 12) & Reflection / DDGI GI
		std::shared_ptr<rhi::IGpuTexture> skyTex = scene.environment.skyboxTexture;
		if (!skyTex && !scene.environment.skyboxTexturePath.empty())
		{
			skyTex = getOrCreateTexture(scene.environment.skyboxTexturePath);
		}
		if (!skyTex)
			skyTex =
				m_environment.proceduralEnvIBLTexture ? m_environment.proceduralEnvIBLTexture : m_defaults.blackTexture;
		if (skyTex) m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);

		auto specProbe = m_environment.specularIBLTexture
							 ? m_environment.specularIBLTexture
							 : (m_environment.proceduralEnvIBLTexture ? m_environment.proceduralEnvIBLTexture : skyTex);
		if (specProbe) m_context->setShaderResourcePS(DF_SLOT_TEX_SPECULAR_IBL, specProbe);

		auto irradProbe = m_environment.irradianceIBLTexture ? m_environment.irradianceIBLTexture
															 : (specProbe ? specProbe : m_defaults.blackTexture);
		if (irradProbe) m_context->setShaderResourcePS(DF_SLOT_TEX_IRRADIANCE_IBL, irradProbe);

		if (m_environment.brdfLutTexture)
			m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, m_environment.brdfLutTexture);

		if (m_ddgi.radianceAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, m_ddgi.radianceAtlas);
		if (m_ddgi.depthAtlas) m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, m_ddgi.depthAtlas);
		if (m_ddgi.probeOffsetsBuffer)
			m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, m_ddgi.probeOffsetsBuffer);
		if (m_cb.ddgi) m_context->setConstantBufferPS(DF_SLOT_CB_DDGI, m_cb.ddgi);

		if (scene.environment.enableContactShadows && m_targets.depthCopyTexture)
		{
			m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, m_targets.depthCopyTexture);
		}

		if (m_states.samplerLinearWrap) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerAnisoWrap) m_context->setSamplerPS(DF_SLOT_SMP_ANISO_WRAP, m_states.samplerAnisoWrap);
		if (m_states.samplerLinearClamp) m_context->setSamplerPS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerPS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_states.samplerShadow) m_context->setSamplerPS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);

		if (m_cb.shadow) m_context->setConstantBufferPS(DF_SLOT_CB_SHADOW, m_cb.shadow);

		const RenderTerrainInstance* terrain = scene.terrains.empty() ? nullptr : &scene.terrains[0];

		for (const auto& fi : scene.foliage)
		{
			uint32_t count = 0;
			auto it = m_resources.foliageBuffers.find(fi.entityId);
			if (it == m_resources.foliageBuffers.end())
			{
				std::vector<GrassInstanceData> instances;
				math::Vector3 foliageCenter = math::getTranslation(fi.world);
				float halfDimX = fi.component.patchDimensions.x * 0.5f;
				float halfDimZ = fi.component.patchDimensions.y * 0.5f;

				if (fi.component.bladeCount >= 1024)
				{
					const uint32_t chunkSize = 2048;
					const uint32_t numChunks = (fi.component.bladeCount + chunkSize - 1) / chunkSize;
					std::vector<std::vector<GrassInstanceData>> chunkInstances(numChunks);

					df::EngineContext::get().threadPool.parallelFor(numChunks,
						[&](size_t chunkIdx)
						{
							uint32_t startBlade = static_cast<uint32_t>(chunkIdx) * chunkSize;
							uint32_t endBlade = std::min(startBlade + chunkSize, fi.component.bladeCount);

							uint32_t rngState = 2166136261u ^ (fi.entityId * 16777619u) ^
												(static_cast<uint32_t>(chunkIdx) * 747796405u);
							auto lcgRand = [&]() -> float
							{
								rngState = rngState * 1664525u + 1013904223u;
								return static_cast<float>(rngState & 0x00FFFFFFu) / static_cast<float>(0x00FFFFFFu);
							};

							auto& localInstances = chunkInstances[chunkIdx];
							localInstances.reserve(endBlade - startBlade);

							for (uint32_t b = startBlade; b < endBlade; ++b)
							{
								float rx = (lcgRand() * 2.0f - 1.0f) * halfDimX;
								float rz = (lcgRand() * 2.0f - 1.0f) * halfDimZ;
								math::Vector3 worldPos = foliageCenter + math::Vector3(rx, 0.0f, rz);

								if (fi.component.snapToTerrain && terrain)
								{
									math::Vector3 terrainCenter = math::getTranslation(terrain->world);
									float localTerrainX = worldPos.x - terrainCenter.x;
									float localTerrainZ = worldPos.z - terrainCenter.z;

									float h = TerrainHeightfield::sampleHeight(terrain->component, localTerrainX,
												  localTerrainZ) +
											  terrainCenter.y;
									math::Vector3 normal = TerrainHeightfield::sampleNormal(terrain->component,
										localTerrainX, localTerrainZ);
									float slope = 1.0f - normal.y;

									if (h < fi.component.minAltitude || h > fi.component.maxAltitude ||
										slope > fi.component.maxSlope)
									{
										continue;
									}
									worldPos.y = h;
								}

								float hScale =
									std::lerp(fi.component.bladeHeightMin, fi.component.bladeHeightMax, lcgRand());
								float yaw = lcgRand() * 6.2831853f;
								float colorVar = lcgRand();

								GrassInstanceData gid{};
								gid.positionScale = math::Vector4(worldPos.x, worldPos.y, worldPos.z, hScale);
								gid.rotationColor =
									math::Vector4(std::sin(yaw), std::cos(yaw), fi.component.bladeWidth, colorVar);
								localInstances.push_back(gid);
							}
						});

					size_t totalBlades = 0;
					for (const auto& chunk : chunkInstances)
					{
						totalBlades += chunk.size();
					}
					instances.reserve(totalBlades);
					for (auto& chunk : chunkInstances)
					{
						instances.insert(instances.end(), std::make_move_iterator(chunk.begin()),
							std::make_move_iterator(chunk.end()));
					}
				}
				else
				{
					uint32_t rngState = 2166136261u ^ (fi.entityId * 16777619u);
					auto lcgRand = [&]() -> float
					{
						rngState = rngState * 1664525u + 1013904223u;
						return static_cast<float>(rngState & 0x00FFFFFFu) / static_cast<float>(0x00FFFFFFu);
					};

					instances.reserve(fi.component.bladeCount);

					for (uint32_t b = 0; b < fi.component.bladeCount; ++b)
					{
						float rx = (lcgRand() * 2.0f - 1.0f) * halfDimX;
						float rz = (lcgRand() * 2.0f - 1.0f) * halfDimZ;
						math::Vector3 worldPos = foliageCenter + math::Vector3(rx, 0.0f, rz);

						if (fi.component.snapToTerrain && terrain)
						{
							math::Vector3 terrainCenter = math::getTranslation(terrain->world);
							float localTerrainX = worldPos.x - terrainCenter.x;
							float localTerrainZ = worldPos.z - terrainCenter.z;

							float h =
								TerrainHeightfield::sampleHeight(terrain->component, localTerrainX, localTerrainZ) +
								terrainCenter.y;
							math::Vector3 normal =
								TerrainHeightfield::sampleNormal(terrain->component, localTerrainX, localTerrainZ);
							float slope = 1.0f - normal.y;

							if (h < fi.component.minAltitude || h > fi.component.maxAltitude ||
								slope > fi.component.maxSlope)
							{
								continue;
							}
							worldPos.y = h;
						}

						float hScale = std::lerp(fi.component.bladeHeightMin, fi.component.bladeHeightMax, lcgRand());
						float yaw = lcgRand() * 6.2831853f;
						float colorVar = lcgRand();

						GrassInstanceData gid{};
						gid.positionScale = math::Vector4(worldPos.x, worldPos.y, worldPos.z, hScale);
						gid.rotationColor =
							math::Vector4(std::sin(yaw), std::cos(yaw), fi.component.bladeWidth, colorVar);
						instances.push_back(gid);
					}
				}

				if (instances.empty())
				{
					GrassInstanceData dummy{};
					dummy.positionScale = math::Vector4(0.0f, -9999.0f, 0.0f, 0.0f);
					dummy.rotationColor = math::Vector4(0.0f, 1.0f, 0.0f, 0.0f);
					instances.push_back(dummy);
				}

				rhi::GpuBufferDesc instBufDesc{};
				instBufDesc.size = static_cast<uint32_t>(instances.size() * sizeof(GrassInstanceData));
				instBufDesc.usage = rhi::BufferUsage::Immutable;
				instBufDesc.bindFlags = rhi::BufferBindFlags::ShaderResource;
				instBufDesc.structureByteStride = sizeof(GrassInstanceData);
				auto bufRes = m_device.createBuffer(instBufDesc, instances.data());
				if (bufRes.isOk())
				{
					m_resources.foliageBuffers[fi.entityId] = *bufRes;
					m_resources.foliageCounts[fi.entityId] = static_cast<uint32_t>(instances.size());
					count = static_cast<uint32_t>(instances.size());
				}
			}
			else
			{
				count = m_resources.foliageCounts[fi.entityId];
			}

			if (count == 0) continue;

			CBFoliage cb{};
			cb.windParams = math::Vector4(fi.component.windSpeed, fi.component.windStrength, fi.component.windFrequency,
				fi.component.maxDrawDistance);
			cb.rootColor = math::Vector4(fi.component.rootColor.R(), fi.component.rootColor.G(),
				fi.component.rootColor.B(), fi.component.rootColor.A());
			cb.tipColor = math::Vector4(fi.component.tipColor.R(), fi.component.tipColor.G(), fi.component.tipColor.B(),
				fi.component.tipColor.A());
			if (m_cb.foliage)
			{
				m_context->updateSubresource(m_cb.foliage, &cb, sizeof(cb));
				m_context->setConstantBufferVS(DF_SLOT_CB_FOLIAGE, m_cb.foliage);
				m_context->setConstantBufferPS(DF_SLOT_CB_FOLIAGE, m_cb.foliage);
			}

			CBPerObject obj{};
			obj.worldMatrix = fi.world;
			obj.invWorldMatrix = fi.world.Invert();
			obj.entityId = fi.entityId;

			auto alloc = m_uploadRing.allocate(sizeof(CBPerObject), &obj);
			if (alloc.isValid())
			{
				m_context->setConstantBufferSubrangeVS(DF_SLOT_CB_PER_OBJECT, alloc.buffer, alloc.firstConstant16,
					alloc.numConstants16);
			}

			m_context->setVertexBuffer(0, m_resources.grassBladeMesh.vertexBuffer, sizeof(VertexMesh), 0);
			m_context->setIndexBuffer(m_resources.grassBladeMesh.indexBuffer, rhi::PixelFormat::R32_UINT, 0);

			m_context->setShaderResourceBufferVS(0, m_resources.foliageBuffers[fi.entityId]);
			m_context->drawIndexedInstanced(m_resources.grassBladeMesh.indexCount, count, 0, 0, 0);
			m_stats.drawCallCount++;
			m_stats.instanceCount += count;
			m_context->setShaderResourceBufferVS(0, nullptr);
		}

		m_context->setShaderResourcePS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SSAO, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_SPECULAR_IBL, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_IRRADIANCE_IBL, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_BRDF_LUT, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_IRRADIANCE, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_DDGI_DEPTH, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_DDGI_OFFSETS, nullptr);
		m_context->setShaderResourcePS(DF_SLOT_TEX_VOLUMETRIC_FOG, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_GRID, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_CLUSTER_INDICES, nullptr);
		m_context->setShaderResourceBufferPS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setRenderTargets({}, nullptr);
	}

}
