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
		constexpr float kMaxContainerVolumeRatio = 0.60f;
		constexpr float kMinPrimitiveExtent = 0.15f;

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
	}

	// Packs the analytic proxy primitives for GPU probe tracing; returns how many were uploaded.
	uint32_t SceneRenderer::packDDGIPrimitives(const RenderScene& scene,
		std::vector<detail::DDGIBVHSourceMesh>& bvhSources)
	{
		m_ddgi.cachedPrimitives.clear();
		if (m_ddgi.cachedUploadPrimitives.size() != kMaxDDGIPrimitives)
		{
			m_ddgi.cachedUploadPrimitives.resize(kMaxDDGIPrimitives);
		}

		uint32_t gpuPrimCount = 0u;
		if (scene.environment.enableDDGI && m_ddgi.primitivesBuffer && !scene.meshes.empty())
		{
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

			for (const auto& mesh : scene.meshes)
			{
				packDDGIMeshPrimitives(mesh, sceneAabbVolume, gpuPrimCount, bvhSources);
			}

			if (gpuPrimCount > 0u)
			{
				m_context->updateSubresource(m_ddgi.primitivesBuffer, m_ddgi.cachedUploadPrimitives.data(),
					sizeof(DDGIScenePrimitive) * kMaxDDGIPrimitives);
			}
		}
		return gpuPrimCount;
	}

	// Adds one mesh instance to the DDGI scene: its triangle BVH source and/or its analytic proxy primitives.
	void SceneRenderer::packDDGIMeshPrimitives(const RenderMeshInstance& mesh, float sceneAabbVolume,
		uint32_t& gpuPrimCount, std::vector<detail::DDGIBVHSourceMesh>& bvhSources)
	{
		const GpuMesh& gpu = getOrCreateMesh(mesh.meshPath);
		const bool hasBVH = !gpu.ddgiBvhNodes.empty() && !gpu.ddgiTriangles.empty();

		const bool hasMeshOverride = !mesh.materialPath.empty() && mesh.materialPath != "/engine/Content/Default.mat" &&
									 mesh.materialPath != "Default.mat";
		const Material* overrideMat =
			hasMeshOverride ? (mesh.material ? mesh.material.get() : getOrCreateMaterial(mesh.materialPath).get())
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
				src.overrideMaterial.emissive = bvhOverride->getEmissiveColor() * bvhOverride->getEmissiveIntensity();
				src.overrideMaterial.metallic = bvhOverride->getMetallic();
				src.overrideMaterial.twoSided =
					bvhOverride->isTwoSided() || bvhOverride->isCloth() || bvhOverride->isTransmission();
				src.overrideMaterial.isCloth = bvhOverride->isCloth();
			}
			bvhSources.push_back(std::move(src));
		}

		if (m_ddgi.cachedPrimitives.size() >= kMaxDDGIPrimitives && (hasBVH || gpuPrimCount >= kMaxDDGIPrimitives))
		{
			return;
		}

		const math::BoundingBox modelBounds =
			(gpu.localBounds.Extents.x > 0.0f || gpu.localBounds.Extents.y > 0.0f || gpu.localBounds.Extents.z > 0.0f)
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
				if (modelWorldVol > 1e-4f && subMetrics.obbVolume > kMaxContainerVolumeRatio * modelWorldVol) continue;
				if (sceneAabbVolume > 1e-4f && subMetrics.obbVolume > kMaxContainerVolumeRatio * sceneAabbVolume)
					continue;

				const Material* subMat =
					overrideMat
						? overrideMat
						: (sub.resolvedDefaultMaterial ? sub.resolvedDefaultMaterial
													   : (!sub.defaultMaterialPath.empty()
																 ? getOrCreateMaterial(sub.defaultMaterialPath).get()
																 : mesh.material.get()));

				emitDDGIPrimitive(makeDDGIPrimitive(sub.localBounds, mesh.world, 0.0f, subMat), hasBVH, gpuPrimCount);
			}
		}
		else
		{
			const math::BoundingBox singleBounds =
				(gpu.submeshes.size() == 1 &&
					(gpu.submeshes[0].localBounds.Extents.x > 0.0f || gpu.submeshes[0].localBounds.Extents.y > 0.0f ||
						gpu.submeshes[0].localBounds.Extents.z > 0.0f))
					? gpu.submeshes[0].localBounds
					: modelBounds;
			const WorldBoundsMetrics meshMetrics = computeWorldBoundsMetrics(singleBounds, mesh.world);
			if (meshMetrics.maxExtent < kMinPrimitiveExtent) return;
			if (sceneAabbVolume > 1e-4f && meshMetrics.obbVolume > kMaxContainerVolumeRatio * sceneAabbVolume) return;

			std::string lowerPath = mesh.meshPath;
			std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

			float shapeType = 0.0f;
			if (lowerPath.find("sphere") != std::string::npos) shapeType = 1.0f;
			else if (lowerPath.find("plane") != std::string::npos || lowerPath.find("quad") != std::string::npos)
				shapeType = 2.0f;

			const Material* meshMat =
				mesh.material
					? mesh.material.get()
					: (overrideMat ? overrideMat
								   : (gpu.submeshes.size() == 1 ? gpu.submeshes[0].resolvedDefaultMaterial : nullptr));
			emitDDGIPrimitive(makeDDGIPrimitive(singleBounds, mesh.world, shapeType, meshMat), hasBVH, gpuPrimCount);
		}
	}

	void SceneRenderer::emitDDGIPrimitive(const DDGIScenePrimitive& prim, bool hasBVH, uint32_t& gpuPrimCount)
	{
		if (m_ddgi.cachedPrimitives.size() < kMaxDDGIPrimitives)
		{
			m_ddgi.cachedPrimitives.push_back(prim);
		}
		if (!hasBVH && gpuPrimCount < kMaxDDGIPrimitives)
		{
			m_ddgi.cachedUploadPrimitives[gpuPrimCount++] = prim;
		}
	}
}
