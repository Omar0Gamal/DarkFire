#include "SceneRenderer.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"
#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"
#include "Engine/Core/StringParse.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <string>
#include <unordered_set>

namespace df::renderer
{
	GpuMesh SceneRenderer::createGpuMesh(const MeshData& meshData)
	{
		DF_PROFILE_SCOPE("SceneRenderer::CreateGpuMesh");
		GpuMesh mesh;
		if (meshData.vertices.empty() || meshData.indices.empty())
		{
			return mesh;
		}

		// Vertex Buffer
		rhi::GpuBufferDesc vbDesc{};
		vbDesc.size = meshData.vertices.size() * sizeof(VertexMesh);
		vbDesc.usage = rhi::BufferUsage::Default;
		vbDesc.bindFlags = rhi::BufferBindFlags::VertexBuffer;
		auto vbRes = m_device.createBuffer(vbDesc, meshData.vertices.data());
		if (vbRes.isOk()) mesh.vertexBuffer = *vbRes;

		// Index Buffer
		rhi::GpuBufferDesc ibDesc{};
		ibDesc.size = meshData.indices.size() * sizeof(uint32_t);
		ibDesc.usage = rhi::BufferUsage::Default;
		ibDesc.bindFlags = rhi::BufferBindFlags::IndexBuffer;
		auto ibRes = m_device.createBuffer(ibDesc, meshData.indices.data());
		if (ibRes.isOk()) mesh.indexBuffer = *ibRes;

		mesh.indexCount = static_cast<uint32_t>(meshData.indices.size());
		mesh.submeshes = meshData.submeshes;
		mesh.lodLevels = meshData.lodLevels;
		mesh.localBounds = meshData.localBounds;
		mesh.shadowOpaqueStartIndex = meshData.shadowOpaqueStartIndex;
		mesh.shadowOpaqueIndexCount = meshData.shadowOpaqueIndexCount;

		for (Submesh& sub : mesh.submeshes)
		{
			if (!sub.defaultMaterialPath.empty())
			{
				auto mat = getOrCreateMaterial(sub.defaultMaterialPath);
				sub.resolvedDefaultMaterial = mat.get();
				sub.isTwoSided = (mat && mat->isTwoSided()) || sub.isAlphaCutout;
			}
		}

		for (MeshLodLevel& lod : mesh.lodLevels)
		{
			for (Submesh& sub : lod.submeshes)
			{
				if (!sub.defaultMaterialPath.empty())
				{
					auto mat = getOrCreateMaterial(sub.defaultMaterialPath);
					sub.resolvedDefaultMaterial = mat.get();
					sub.isTwoSided = (mat && mat->isTwoSided()) || sub.isAlphaCutout;
				}
			}
		}

		return mesh;
	}

	void SceneRenderer::buildGpuMeshDDGIBVH(const MeshData& meshData, GpuMesh& gpu)
	{
		const std::vector<Submesh>& srcSubmeshes =
			!meshData.submeshes.empty() ? meshData.submeshes
										: ((!gpu.lodLevels.empty() && !gpu.lodLevels.front().submeshes.empty())
												  ? gpu.lodLevels.front().submeshes
												  : gpu.submeshes);

		std::vector<detail::DDGISubmeshMaterial> subMats;
		subMats.reserve(std::max<size_t>(srcSubmeshes.size(), 1u));

		if (srcSubmeshes.empty())
		{
			subMats.push_back(detail::DDGISubmeshMaterial{});
		}
		else
		{
			for (const Submesh& sub : srcSubmeshes)
			{
				detail::DDGISubmeshMaterial sm{};
				const Material* mat = sub.resolvedDefaultMaterial;
				if (!mat && !sub.defaultMaterialPath.empty())
				{
					mat = getOrCreateMaterial(sub.defaultMaterialPath).get();
				}
				if (mat)
				{
					const math::Vector4 base = mat->getBaseColor();
					const math::Vector3 avgTex = getTextureAverageAlbedo(mat->getAlbedoTexturePath());
					sm.albedo = math::Vector3(base.x * avgTex.x, base.y * avgTex.y, base.z * avgTex.z);
					sm.emissive = mat->getEmissiveColor() * mat->getEmissiveIntensity();
					sm.metallic = mat->getMetallic();
					sm.twoSided = sub.isTwoSided || sub.isAlphaCutout || mat->isTwoSided() || mat->isCloth() ||
								  mat->isTransmission();
					sm.isCloth = sub.isCloth || mat->isCloth();
				}
				else
				{
					sm.twoSided = sub.isTwoSided || sub.isAlphaCutout;
					sm.isCloth = sub.isCloth;
				}
				subMats.push_back(sm);
			}
		}

		detail::extractDDGITriangles(meshData, subMats, gpu.ddgiTriangles);
		detail::buildDDGIBVH(gpu.ddgiTriangles, gpu.ddgiBvhNodes);
	}

	const GpuMesh& SceneRenderer::getOrCreateMesh(const std::string& meshPath)
	{
		auto it = m_resources.meshes.find(meshPath);
		if (it != m_resources.meshes.end())
		{
			return it->second;
		}

		MeshData meshData = loadMesh(meshPath);
		GpuMesh gpu = createGpuMesh(meshData);
		if (!meshPath.starts_with("builtin:"))
		{
			buildGpuMeshDDGIBVH(meshData, gpu);
		}
		auto [insertedIt, inserted] = m_resources.meshes.emplace(meshPath, std::move(gpu));
		return insertedIt->second;
	}

	std::shared_ptr<Material> SceneRenderer::getOrCreateMaterial(const std::string& materialPath)
	{
		if (materialPath.empty())
		{
			static auto s_defaultMat = std::make_shared<Material>("DefaultMaterial");
			return s_defaultMat;
		}

		auto it = m_resources.materials.find(materialPath);
		if (it != m_resources.materials.end())
		{
			return it->second;
		}

		if (materialPath.starts_with("fbx_mat:"))
		{
			auto mat = createFbxMaterial(materialPath.substr(8));
			m_resources.materials[materialPath] = mat;
			return mat;
		}

		auto mat = std::make_shared<Material>(materialPath);
		auto textRes = df::AssetPathResolver::readText(materialPath);
		if (textRes.isOk() && !textRes.value().empty())
		{
			if (!mat->loadFromJson(textRes.value()))
			{
				DF_LOG_WARN("Renderer", "Failed to parse material: {}", materialPath);
			}
		}

		// Resolve texture references onto GPU textures
		if (!mat->getAlbedoTexturePath().empty())
		{
			mat->setAlbedoTexture(getOrCreateTexture(mat->getAlbedoTexturePath(), true));
		}
		if (!mat->getNormalTexturePath().empty())
		{
			mat->setNormalTexture(getOrCreateTexture(mat->getNormalTexturePath(), false));
		}
		if (!mat->getMetallicRoughnessTexturePath().empty())
		{
			mat->setMetallicRoughnessTexture(getOrCreateTexture(mat->getMetallicRoughnessTexturePath(), false));
		}
		if (!mat->getEmissiveTexturePath().empty())
		{
			mat->setEmissiveTexture(getOrCreateTexture(mat->getEmissiveTexturePath(), true));
		}
		if (!mat->getOcclusionTexturePath().empty())
		{
			mat->setOcclusionTexture(getOrCreateTexture(mat->getOcclusionTexturePath(), false));
		}
		if (!mat->getDetailTexturePath().empty())
		{
			mat->setDetailTexture(getOrCreateTexture(mat->getDetailTexturePath(), false));
		}

		m_resources.materials[materialPath] = mat;
		return mat;
	}

	void SceneRenderer::preloadSceneAssets(const RenderScene& scene, const InitProgressCallback& progressCb)
	{
		std::unordered_set<std::string> seenMeshes;
		std::unordered_set<std::string> seenMaterials;
		std::unordered_set<std::string> seenTextures;
		std::vector<std::string> meshPaths;
		std::vector<std::string> materialPaths;
		std::vector<std::pair<std::string, bool>> texturePaths;

		auto addMesh = [&](const std::string& p)
		{
			if (!p.empty() && seenMeshes.insert(p).second) meshPaths.push_back(p);
		};
		auto addMat = [&](const std::string& p)
		{
			if (!p.empty() && seenMaterials.insert(p).second) materialPaths.push_back(p);
		};
		auto addTex = [&](const std::string& p, bool srgb)
		{
			if (!p.empty() && seenTextures.insert(p).second) texturePaths.emplace_back(p, srgb);
		};

		for (const auto& inst : scene.meshes)
		{
			addMesh(inst.meshPath);
			addMat(inst.materialPath);
		}
		for (const auto& decal : scene.decals)
		{
			addTex(decal.albedoTexturePath, true);
			addTex(decal.normalTexturePath, false);
		}
		for (const auto& part : scene.particles)
		{
			addTex(part.texturePath, true);
		}

		const bool hasSky =
			(scene.environment.skyType == SkyType::SkyboxTexture && !scene.environment.skyboxTexturePath.empty());
		const size_t totalWork =
			std::max<size_t>(1, meshPaths.size() * 3 + materialPaths.size() + texturePaths.size() + (hasSky ? 2 : 1));
		size_t completed = 0;

		auto report = [&](const char* stage, const std::string& pathStr)
		{
			if (!progressCb) return;
			const float frac = static_cast<float>(completed) / static_cast<float>(totalWork);
			std::string fname = std::filesystem::path(pathStr).filename().string();
			progressCb(frac, stage, fname.empty() ? pathStr.c_str() : fname.c_str());
		};

		report("Environment & IBL", scene.environment.bakedProbeCubemapPath.empty()
										? "Procedural IBL"
										: scene.environment.bakedProbeCubemapPath);
		updateProceduralEnvIBL(scene);
		++completed;

		if (hasSky)
		{
			report("Environment & IBL", scene.environment.skyboxTexturePath);
			(void)getOrCreateTexture(scene.environment.skyboxTexturePath, false);
			++completed;
		}

		for (const auto& mp : meshPaths)
		{
			const std::string fname = std::filesystem::path(mp).filename().string();
			if (m_resources.meshes.find(mp) != m_resources.meshes.end())
			{
				completed += 3;
				continue;
			}

			report("Meshes (.dfmesh)", fname);
			MeshData meshData = loadMesh(mp);
			++completed;

			report("Materials & Textures", fname);
			GpuMesh gpu = createGpuMesh(meshData);
			++completed;

			if (!mp.starts_with("builtin:"))
			{
				report("DDGI BVH Build", fname);
				buildGpuMeshDDGIBVH(meshData, gpu);
			}
			m_resources.meshes.emplace(mp, std::move(gpu));
			++completed;
		}

		for (const auto& matP : materialPaths)
		{
			report("Materials & Textures", matP);
			(void)getOrCreateMaterial(matP);
			++completed;
		}

		for (const auto& [tp, srgb] : texturePaths)
		{
			report("Scene Textures", tp);
			(void)getOrCreateTexture(tp, srgb);
			++completed;
		}

		if (progressCb)
		{
			progressCb(1.0f, "Ready", "Scene assets loaded");
		}
	}
}
