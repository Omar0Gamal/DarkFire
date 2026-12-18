#include "Engine/Renderer/SceneRenderer.h"
#include "Engine/Renderer/Passes/DDGIInternal.h"
#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"
#include "Engine/Core/Log/Log.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <d3d11.h>

namespace df::renderer
{
	namespace
	{
		struct WorldBoundsMetrics
		{
			math::Vector3 worldMin{1e30f, 1e30f, 1e30f};
			math::Vector3 worldMax{-1e30f, -1e30f, -1e30f};
			float maxExtent = 0.0f;
			float obbVolume = 0.0f;
		};

		WorldBoundsMetrics computeWorldBoundsMetrics(const math::BoundingBox& localBounds, const math::Matrix& world)
		{
			WorldBoundsMetrics metrics;
			const math::Vector3 fullLocalSize(std::max(0.0f, localBounds.Extents.x * 2.0f),
				std::max(0.0f, localBounds.Extents.y * 2.0f), std::max(0.0f, localBounds.Extents.z * 2.0f));

			const math::Vector3 axisX(world._11 * fullLocalSize.x, world._12 * fullLocalSize.x,
				world._13 * fullLocalSize.x);
			const math::Vector3 axisY(world._21 * fullLocalSize.y, world._22 * fullLocalSize.y,
				world._23 * fullLocalSize.y);
			const math::Vector3 axisZ(world._31 * fullLocalSize.z, world._32 * fullLocalSize.z,
				world._33 * fullLocalSize.z);

			metrics.maxExtent = std::max({axisX.Length(), axisY.Length(), axisZ.Length()});
			metrics.obbVolume = std::abs(axisX.Dot(axisY.Cross(axisZ)));

			DirectX::XMFLOAT3 corners[8];
			localBounds.GetCorners(corners);
			for (int i = 0; i < 8; ++i)
			{
				const math::Vector4 c(corners[i].x, corners[i].y, corners[i].z, 1.0f);
				const math::Vector4 wc = math::Vector4::Transform(c, world);
				const math::Vector3 wp(wc.x, wc.y, wc.z);
				metrics.worldMin = math::Vector3::Min(metrics.worldMin, wp);
				metrics.worldMax = math::Vector3::Max(metrics.worldMax, wp);
			}
			return metrics;
		}

		DDGIScenePrimitive makeDDGIPrimitive(const math::BoundingBox& localBounds, const math::Matrix& meshWorld,
			float shapeType, const Material* mat)
		{
			const math::Vector3 safeHalfExtents(std::max(localBounds.Extents.x, 0.025f),
				std::max(localBounds.Extents.y, 0.025f), std::max(localBounds.Extents.z, 0.025f));
			const math::Matrix localBoxToMesh =
				math::Matrix::CreateScale(safeHalfExtents * 2.0f) * math::Matrix::CreateTranslation(localBounds.Center);
			const math::Matrix primWorld = localBoxToMesh * meshWorld;

			DDGIScenePrimitive prim{};
			prim.worldMatrix = primWorld;
			prim.invWorldMatrix = primWorld.Invert();

			math::Vector4 baseCol(0.8f, 0.8f, 0.8f, 1.0f);
			math::Vector3 emissive(0.0f, 0.0f, 0.0f);
			float emissiveIntensity = 0.0f;
			float metallic = 0.0f;
			if (mat)
			{
				baseCol = mat->getBaseColor();
				emissive = mat->getEmissiveColor();
				emissiveIntensity = mat->getEmissiveIntensity();
				metallic = mat->getMetallic();
			}

			prim.albedoShape = math::Vector4(baseCol.x, baseCol.y, baseCol.z, shapeType);
			prim.emissiveFlags = math::Vector4(emissive.x * emissiveIntensity, emissive.y * emissiveIntensity,
				emissive.z * emissiveIntensity, metallic);
			return prim;
		}

		template<typename T>
		void uploadDDGIStructuredBuffer(rhi::IRHIDevice& device, rhi::IDeviceContext& context,
			std::shared_ptr<rhi::IGpuBuffer>& buf, uint32_t& capacity, const std::vector<T>& vec)
		{
			T fallbackZero{};
			const uint32_t needCount = std::max<uint32_t>(static_cast<uint32_t>(vec.size()), 1u);
			const T* dataPtr = vec.empty() ? &fallbackZero : vec.data();

			if (!buf || needCount > capacity)
			{
				rhi::GpuBufferDesc desc{};
				desc.size = static_cast<size_t>(needCount) * sizeof(T);
				desc.usage = rhi::BufferUsage::Default;
				desc.bindFlags = rhi::BufferBindFlags::ShaderResource;
				desc.structureByteStride = sizeof(T);
				auto res = device.createBuffer(desc, dataPtr);
				if (res.isOk())
				{
					buf = *res;
					capacity = needCount;
				}
			}
			else
			{
				context.updateSubresource(buf, dataPtr, static_cast<size_t>(needCount) * sizeof(T));
			}
		}
	}

	void SceneRenderer::passDDGI(const RenderScene& scene)
	{
		DF_PROFILE_SCOPE("passDDGI");
		if (!scene.environment.enableDDGI)
		{
			m_ddgi.historyValid = false;
		}
		else if ((m_ddgi.prevOrigin - scene.environment.ddgiOrigin).LengthSquared() > 1e-4f ||
				 (m_ddgi.prevCounts - scene.environment.ddgiProbeCounts).LengthSquared() > 1e-4f ||
				 std::abs(m_ddgi.prevSpacing - scene.environment.ddgiProbeSpacing) > 1e-4f)
		{
			m_ddgi.historyValid = false;
			m_ddgi.prevOrigin = scene.environment.ddgiOrigin;
			m_ddgi.prevCounts = scene.environment.ddgiProbeCounts;
			m_ddgi.prevSpacing = scene.environment.ddgiProbeSpacing;
		}

		// Pack per-submesh / per-mesh analytical proxy primitives and triangle BVH for GPU probe raytracing
		m_ddgi.cachedPrimitives.clear();
		if (m_ddgi.cachedUploadPrimitives.size() != kMaxDDGIPrimitives)
		{
			m_ddgi.cachedUploadPrimitives.resize(kMaxDDGIPrimitives);
		}

		uint32_t gpuPrimCount = 0u;
		std::vector<detail::DDGIBVHSourceMesh> bvhSources;
		if (scene.environment.enableDDGI && m_ddgi.primitivesBuffer && !scene.meshes.empty())
		{
			constexpr float kMaxContainerVolumeRatio = 0.60f;
			constexpr float kMinPrimitiveExtent = 0.15f;

			math::Vector3 sceneMin(1e30f, 1e30f, 1e30f);
			math::Vector3 sceneMax(-1e30f, -1e30f, -1e30f);
			if (scene.meshes.size() > 1)
			{
				for (const auto& mesh : scene.meshes)
				{
					const GpuMesh& gpu = getOrCreateMesh(mesh.meshPath);
					const math::BoundingBox bounds =
						(gpu.localBounds.Extents.x > 0.0f || gpu.localBounds.Extents.y > 0.0f ||
							gpu.localBounds.Extents.z > 0.0f)
							? gpu.localBounds
							: math::BoundingBox(math::Vector3(0.0f, 0.0f, 0.0f), math::Vector3(0.5f, 0.5f, 0.5f));
					const WorldBoundsMetrics meshMetrics = computeWorldBoundsMetrics(bounds, mesh.world);
					sceneMin = math::Vector3::Min(sceneMin, meshMetrics.worldMin);
					sceneMax = math::Vector3::Max(sceneMax, meshMetrics.worldMax);
				}
			}
			const math::Vector3 sceneSpan = math::Vector3::Max(sceneMax - sceneMin, math::Vector3(0.0f, 0.0f, 0.0f));
			const float sceneAabbVolume = (scene.meshes.size() > 1) ? (sceneSpan.x * sceneSpan.y * sceneSpan.z) : 0.0f;

			auto emitPrimitive = [&](const DDGIScenePrimitive& prim, bool hasBVH)
			{
				if (m_ddgi.cachedPrimitives.size() < kMaxDDGIPrimitives)
				{
					m_ddgi.cachedPrimitives.push_back(prim);
				}
				if (!hasBVH && gpuPrimCount < kMaxDDGIPrimitives)
				{
					m_ddgi.cachedUploadPrimitives[gpuPrimCount++] = prim;
				}
			};

			for (const auto& mesh : scene.meshes)
			{
				const GpuMesh& gpu = getOrCreateMesh(mesh.meshPath);
				const bool hasBVH = !gpu.ddgiBvhNodes.empty() && !gpu.ddgiTriangles.empty();

				const bool hasMeshOverride = !mesh.materialPath.empty() &&
											 mesh.materialPath != "/engine/Content/Default.mat" &&
											 mesh.materialPath != "Default.mat";
				const Material* overrideMat =
					hasMeshOverride
						? (mesh.material ? mesh.material.get() : getOrCreateMaterial(mesh.materialPath).get())
						: nullptr;
				const Material* bvhOverride = overrideMat ? overrideMat : mesh.material.get();

				if (hasBVH)
				{
					detail::DDGIBVHSourceMesh src{};
					src.meshPath = mesh.meshPath;
					src.world = mesh.world;
					src.gpu = &gpu;
					src.hasMaterialOverride = (bvhOverride != nullptr);
					src.materialIdentity = bvhOverride;
					if (bvhOverride)
					{
						const math::Vector4 bc = bvhOverride->getBaseColor();
						const math::Vector3 avgTex = getTextureAverageAlbedo(bvhOverride->getAlbedoTexturePath());
						src.overrideMaterial.albedo = math::Vector3(bc.x * avgTex.x, bc.y * avgTex.y, bc.z * avgTex.z);
						src.overrideMaterial.emissive =
							bvhOverride->getEmissiveColor() * bvhOverride->getEmissiveIntensity();
						src.overrideMaterial.metallic = bvhOverride->getMetallic();
						src.overrideMaterial.twoSided =
							bvhOverride->isTwoSided() || bvhOverride->isCloth() || bvhOverride->isTransmission();
						src.overrideMaterial.isCloth = bvhOverride->isCloth();
					}
					bvhSources.push_back(std::move(src));
				}

				if (m_ddgi.cachedPrimitives.size() >= kMaxDDGIPrimitives &&
					(hasBVH || gpuPrimCount >= kMaxDDGIPrimitives))
				{
					continue;
				}

				const math::BoundingBox modelBounds =
					(gpu.localBounds.Extents.x > 0.0f || gpu.localBounds.Extents.y > 0.0f ||
						gpu.localBounds.Extents.z > 0.0f)
						? gpu.localBounds
						: math::BoundingBox(math::Vector3(0.0f, 0.0f, 0.0f), math::Vector3(0.5f, 0.5f, 0.5f));

				if (gpu.submeshes.size() > 1)
				{
					const float modelWorldVol = computeWorldBoundsMetrics(modelBounds, mesh.world).obbVolume;
					for (const Submesh& sub : gpu.submeshes)
					{
						if (m_ddgi.cachedPrimitives.size() >= kMaxDDGIPrimitives) break;

						const WorldBoundsMetrics subMetrics = computeWorldBoundsMetrics(sub.localBounds, mesh.world);
						if (subMetrics.maxExtent < kMinPrimitiveExtent) continue;
						if (modelWorldVol > 1e-4f && subMetrics.obbVolume > kMaxContainerVolumeRatio * modelWorldVol)
							continue;
						if (sceneAabbVolume > 1e-4f &&
							subMetrics.obbVolume > kMaxContainerVolumeRatio * sceneAabbVolume)
							continue;

						const Material* subMat =
							overrideMat ? overrideMat
										: (sub.resolvedDefaultMaterial
												  ? sub.resolvedDefaultMaterial
												  : (!sub.defaultMaterialPath.empty()
															? getOrCreateMaterial(sub.defaultMaterialPath).get()
															: mesh.material.get()));

						emitPrimitive(makeDDGIPrimitive(sub.localBounds, mesh.world, 0.0f, subMat), hasBVH);
					}
				}
				else
				{
					const math::BoundingBox singleBounds =
						(gpu.submeshes.size() == 1 && (gpu.submeshes[0].localBounds.Extents.x > 0.0f ||
														  gpu.submeshes[0].localBounds.Extents.y > 0.0f ||
														  gpu.submeshes[0].localBounds.Extents.z > 0.0f))
							? gpu.submeshes[0].localBounds
							: modelBounds;
					const WorldBoundsMetrics meshMetrics = computeWorldBoundsMetrics(singleBounds, mesh.world);
					if (meshMetrics.maxExtent < kMinPrimitiveExtent) continue;
					if (sceneAabbVolume > 1e-4f && meshMetrics.obbVolume > kMaxContainerVolumeRatio * sceneAabbVolume)
						continue;

					std::string lowerPath = mesh.meshPath;
					std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(),
						[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

					float shapeType = 0.0f;
					if (lowerPath.find("sphere") != std::string::npos) shapeType = 1.0f;
					else if (lowerPath.find("plane") != std::string::npos ||
							 lowerPath.find("quad") != std::string::npos)
						shapeType = 2.0f;

					const Material* meshMat =
						mesh.material
							? mesh.material.get()
							: (overrideMat ? overrideMat
										   : (gpu.submeshes.size() == 1 ? gpu.submeshes[0].resolvedDefaultMaterial
																		: nullptr));
					emitPrimitive(makeDDGIPrimitive(singleBounds, mesh.world, shapeType, meshMat), hasBVH);
				}
			}

			if (gpuPrimCount > 0u)
			{
				m_context->updateSubresource(m_ddgi.primitivesBuffer, m_ddgi.cachedUploadPrimitives.data(),
					sizeof(DDGIScenePrimitive) * kMaxDDGIPrimitives);
			}
		}

		// Build / upload world-space DDGI Triangle BVH when imported meshes are present
		if (bvhSources.empty())
		{
			m_ddgi.cachedBVHNodeCount = 0u;
			m_ddgi.cachedBVHHash = 0u;
			m_ddgi.cachedBVHs.clear();
			m_ddgi.cachedTriangles.clear();
		}
		else
		{
			const uint64_t sceneHash = detail::computeDDGIBVHSceneHash(bvhSources);
			if (sceneHash != m_ddgi.cachedBVHHash || !m_ddgi.bvhNodesBuffer || !m_ddgi.trianglesBuffer)
			{
				detail::assembleWorldDDGIBVH(bvhSources, m_ddgi.cachedTriangles, m_ddgi.cachedBVHs);
				uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.bvhNodesBuffer, m_ddgi.bvhNodeCapacity,
					m_ddgi.cachedBVHs);
				uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.trianglesBuffer, m_ddgi.triangleCapacity,
					m_ddgi.cachedTriangles);
				m_ddgi.cachedBVHNodeCount = static_cast<uint32_t>(m_ddgi.cachedBVHs.size());
				m_ddgi.cachedBVHHash = sceneHash;
				m_ddgi.historyValid = false;
			}
		}

		if (!m_ddgi.bvhNodesBuffer || !m_ddgi.trianglesBuffer)
		{
			uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.bvhNodesBuffer, m_ddgi.bvhNodeCapacity,
				m_ddgi.cachedBVHs);
			uploadDDGIStructuredBuffer(m_device, *m_context, m_ddgi.trianglesBuffer, m_ddgi.triangleCapacity,
				m_ddgi.cachedTriangles);
		}

		CBDDGI cbDDGI{};
		cbDDGI.gridOriginSpacing = math::Vector4(scene.environment.ddgiOrigin.x, scene.environment.ddgiOrigin.y,
			scene.environment.ddgiOrigin.z,
			scene.environment.ddgiProbeSpacing > 0.1f ? scene.environment.ddgiProbeSpacing : 2.0f);
		cbDDGI.gridCountsExtents = math::Vector4(scene.environment.ddgiProbeCounts.x,
			scene.environment.ddgiProbeCounts.y, scene.environment.ddgiProbeCounts.z,
			scene.environment.ddgiNormalBias > 0.001f ? scene.environment.ddgiNormalBias : 0.15f);
		cbDDGI.ddgiParams = math::Vector4(
			scene.environment.ddgiEnergyPreservation > 0.0f ? scene.environment.ddgiEnergyPreservation : 0.85f,
			m_ddgi.historyValid ? (scene.environment.ddgiHysteresis > 0.0f ? scene.environment.ddgiHysteresis : 0.95f)
								: 0.0f,
			scene.environment.ddgiIntensity > 0.0f ? scene.environment.ddgiIntensity : 1.0f,
			scene.environment.enableDDGI ? 1.0f : 0.0f);
		cbDDGI.bounceParams = math::Vector4(std::max(scene.environment.ddgiAlbedoBoost, 1.0f),
			std::clamp(scene.environment.ddgiUnoccludedSkyFraction, 0.0f, 1.0f), 0.0f, 0.0f);
		cbDDGI.ddgiPrimitiveCounts = {gpuPrimCount, m_temporal.frameIndex, m_ddgi.cachedBVHNodeCount,
			static_cast<uint32_t>(scene.environment.skyType)};

		if (m_cb.ddgi)
		{
			m_context->updateSubresource(m_cb.ddgi, &cbDDGI, sizeof(cbDDGI));
			m_context->setConstantBufferCS(DF_SLOT_CB_DDGI, m_cb.ddgi);
		}

		if (!scene.environment.enableDDGI || !m_ddgi.radianceAtlas || !m_ddgi.depthAtlas ||
			!m_shaders.csDDGIRadianceGather.isValid() || !m_shaders.csDDGIDepthGather.isValid())
		{
			return;
		}

		uint32_t countX = static_cast<uint32_t>(std::max(1.0f, scene.environment.ddgiProbeCounts.x));
		uint32_t countY = static_cast<uint32_t>(std::max(1.0f, scene.environment.ddgiProbeCounts.y));
		uint32_t countZ = static_cast<uint32_t>(std::max(1.0f, scene.environment.ddgiProbeCounts.z));
		uint32_t totalProbes = countX * countY * countZ;
		if (totalProbes == 0) return;

		// Deterministic CPU probe relocation on grid reset / history invalidation:
		// Pushes probes trapped inside solid geometry or hugging walls cleanly into free space.
		if (!m_ddgi.historyValid && m_ddgi.probeOffsetsBuffer)
		{
			const math::Vector3 origin(cbDDGI.gridOriginSpacing.x, cbDDGI.gridOriginSpacing.y,
				cbDDGI.gridOriginSpacing.z);
			const std::span<const DDGIScenePrimitive> nonBvhSpan(m_ddgi.cachedUploadPrimitives.data(), gpuPrimCount);
			auto probeOffsets = detail::computeDDGIProbeOffsets(origin, countX, countY, countZ,
				cbDDGI.gridOriginSpacing.w, nonBvhSpan, m_ddgi.cachedBVHs, m_ddgi.cachedTriangles, kMaxDDGIProbes);
			m_context->updateSubresource(m_ddgi.probeOffsetsBuffer, probeOffsets.data(),
				sizeof(math::Vector4) * kMaxDDGIProbes);

			uint32_t inactive = 0u, relocated = 0u;
			const uint32_t probeCount = std::min(totalProbes, kMaxDDGIProbes);
			for (uint32_t i = 0; i < probeCount; ++i)
			{
				const math::Vector4& o = probeOffsets[i];
				if (o.w < 0.5f) ++inactive;
				else if (o.x != 0.0f || o.y != 0.0f || o.z != 0.0f) ++relocated;
			}
			DF_LOG_INFO("DDGI",
				"Probe relocation: {} probes, {} active ({} relocated), {} deactivated; {} BVH nodes, {} proxy "
				"primitives",
				probeCount, probeCount - inactive, relocated, inactive, m_ddgi.cachedBVHNodeCount, gpuPrimCount);
		}

		// Preserve previous frame's atlases in SRV history buffers for temporal hysteresis
		auto* nativeCtx = static_cast<ID3D11DeviceContext*>(m_device.getNativeContext());
		if (nativeCtx && m_ddgi.historyValid)
		{
			if (m_ddgi.radianceHistory)
			{
				nativeCtx->CopyResource(static_cast<ID3D11Resource*>(m_ddgi.radianceHistory->getNativeHandle()),
					static_cast<ID3D11Resource*>(m_ddgi.radianceAtlas->getNativeHandle()));
			}
			if (m_ddgi.depthHistory)
			{
				nativeCtx->CopyResource(static_cast<ID3D11Resource*>(m_ddgi.depthHistory->getNativeHandle()),
					static_cast<ID3D11Resource*>(m_ddgi.depthAtlas->getNativeHandle()));
			}
		}

		if (m_cb.pass) m_context->setConstantBufferCS(DF_SLOT_CB_PER_PASS, m_cb.pass);
		if (m_cb.view) m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, m_cb.view);
		if (m_cb.shadow) m_context->setConstantBufferCS(DF_SLOT_CB_SHADOW, m_cb.shadow);
		if (m_lighting.lights) m_context->setShaderResourceBufferCS(DF_SLOT_BUF_LIGHTS, m_lighting.lights);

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
		auto irradProbe = m_environment.irradianceIBLTexture
							  ? m_environment.irradianceIBLTexture
							  : (m_environment.specularIBLTexture ? m_environment.specularIBLTexture : skyTex);

		if (skyTex) m_context->setShaderResourceCS(DF_SLOT_TEX_SKY_EQUIRECT, skyTex);
		if (irradProbe) m_context->setShaderResourceCS(DF_SLOT_TEX_IRRADIANCE_IBL, irradProbe);
		if (m_targets.shadowMapTexture)
			m_context->setShaderResourceCS(DF_SLOT_TEX_SHADOW_MAP, m_targets.shadowMapTexture);
		if (m_targets.depthTexture) m_context->setShaderResourceCS(DF_SLOT_TEX_DEPTH, m_targets.depthTexture);

		if (m_states.samplerLinearWrap) m_context->setSamplerCS(DF_SLOT_SMP_LINEAR_WRAP, m_states.samplerLinearWrap);
		if (m_states.samplerLinearClamp) m_context->setSamplerCS(DF_SLOT_SMP_LINEAR_CLAMP, m_states.samplerLinearClamp);
		if (m_states.samplerPointClamp) m_context->setSamplerCS(DF_SLOT_SMP_POINT_CLAMP, m_states.samplerPointClamp);
		if (m_states.samplerShadow) m_context->setSamplerCS(DF_SLOT_SMP_SHADOW, m_states.samplerShadow);

		// 1. Radiance gather pass (8x8 threads per probe)
		if (m_ddgi.radianceHistory) m_context->setShaderResourceCS(0, m_ddgi.radianceHistory);
		if (m_ddgi.primitivesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_PRIMITIVES, m_ddgi.primitivesBuffer);
		if (m_ddgi.bvhNodesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_BVH_NODES, m_ddgi.bvhNodesBuffer);
		if (m_ddgi.trianglesBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_TRIANGLES, m_ddgi.trianglesBuffer);
		if (m_ddgi.probeOffsetsBuffer)
			m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_OFFSETS, m_ddgi.probeOffsetsBuffer);
		if (m_ddgi.depthHistory) m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_AUX_DEPTH, m_ddgi.depthHistory);
		m_shaders.csDDGIRadianceGather.setOutput(*m_context, 0, m_ddgi.radianceAtlas);
		m_shaders.csDDGIRadianceGather.dispatchGroups(*m_context, 1, 1, totalProbes);
		m_context->setUnorderedAccessViewCS(0, nullptr);
		m_context->setShaderResourceCS(0, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_DDGI_AUX_DEPTH, nullptr);

		// 2. Depth gather pass (16x16 threads per probe)
		if (m_ddgi.depthHistory) m_context->setShaderResourceCS(0, m_ddgi.depthHistory);
		m_shaders.csDDGIDepthGather.setOutput(*m_context, 0, m_ddgi.depthAtlas);
		m_shaders.csDDGIDepthGather.dispatchGroups(*m_context, 1, 1, totalProbes);
		m_context->setUnorderedAccessViewCS(0, nullptr);
		m_context->setShaderResourceCS(0, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_PRIMITIVES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_BVH_NODES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_TRIANGLES, nullptr);
		m_context->setShaderResourceBufferCS(DF_SLOT_BUF_DDGI_OFFSETS, nullptr);

		m_ddgi.historyValid = true;

		if (m_lighting.lights) m_context->setShaderResourceBufferCS(DF_SLOT_BUF_LIGHTS, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SKY_EQUIRECT, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_IRRADIANCE_IBL, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_SHADOW_MAP, nullptr);
		m_context->setShaderResourceCS(DF_SLOT_TEX_DEPTH, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_DDGI, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_SHADOW, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_PASS, nullptr);
		m_context->setConstantBufferCS(DF_SLOT_CB_PER_VIEW, nullptr);
	}
}
