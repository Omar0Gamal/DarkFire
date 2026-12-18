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
			std::string rest = materialPath.substr(8);
			std::string matName;
			std::string albedoPath;
			std::string normalPath;
			std::string roughnessPath;
			std::string metallicPath;
			std::string cutoutStr;
			std::string transmissionStr;
			std::string clothStr;
			std::string roughnessFactorStr;
			std::string metalRoughPath;
			std::string emissivePath;

			size_t firstPipe = rest.find('|');
			if (firstPipe == std::string::npos)
			{
				matName = rest;
			}
			else
			{
				matName = rest.substr(0, firstPipe);
				std::string params = rest.substr(firstPipe + 1);
				size_t start = 0;
				while (start < params.length())
				{
					size_t nextPipe = params.find('|', start);
					std::string token =
						(nextPipe == std::string::npos) ? params.substr(start) : params.substr(start, nextPipe - start);
					size_t eq = token.find('=');
					if (eq != std::string::npos)
					{
						std::string key = token.substr(0, eq);
						std::string val = token.substr(eq + 1);
						if (key == "albedo") albedoPath = val;
						else if (key == "normal") normalPath = val;
						else if (key == "roughness") roughnessPath = val;
						else if (key == "metallic") metallicPath = val;
						else if (key == "cutout") cutoutStr = val;
						else if (key == "transmission") transmissionStr = val;
						else if (key == "cloth") clothStr = val;
						else if (key == "roughnessFactor") roughnessFactorStr = val;
						else if (key == "metalrough") metalRoughPath = val;
						else if (key == "emissive") emissivePath = val;
					}
					if (nextPipe == std::string::npos) break;
					start = nextPipe + 1;
				}
			}

			auto mat = std::make_shared<Material>(matName);
			if (!albedoPath.empty())
			{
				mat->setAlbedoPath(albedoPath);
				mat->setAlbedoTexture(getOrCreateTexture(albedoPath, true));
			}
			if (!normalPath.empty())
			{
				mat->setNormalPath(normalPath);
				mat->setNormalTexture(getOrCreateTexture(normalPath, false));
				// Unity FBX normal maps are authored in OpenGL (+Y) format; flip Y for DirectX (-Y)
				mat->setFlipNormalY(true);
			}
			if (!roughnessPath.empty() || !metallicPath.empty())
			{
				auto ormTex = getOrCreateORMTexture(roughnessPath, metallicPath);
				mat->setMetallicRoughnessPath("orm:" + roughnessPath + "|" + metallicPath);
				mat->setMetallicRoughnessTexture(ormTex);
				mat->setORMPacked(true);
				mat->setRoughness(1.0f);
				mat->setMetallic(
					(!metallicPath.empty() && metallicPath.find("Dielectric") == std::string::npos) ? 1.0f : 0.0f);
			}

			if (!metalRoughPath.empty())
			{
				// Lumberyard/UE packed map in the FBX specular slot: R = occlusion, G = roughness, B = metalness.
				// Assets authored this way also use DirectX (+Y down) normal maps, so no Y flip.
				mat->setMetallicRoughnessPath(metalRoughPath);
				mat->setMetallicRoughnessTexture(getOrCreateTexture(metalRoughPath, false));
				mat->setORMPacked(true);
				mat->setRoughness(1.0f);
				mat->setMetallic(1.0f);
				mat->setFlipNormalY(false);
			}
			if (!emissivePath.empty())
			{
				mat->setEmissivePath(emissivePath);
				mat->setEmissiveTexture(getOrCreateTexture(emissivePath, true));
				mat->setEmissiveColor(math::Vector3(1.0f, 1.0f, 1.0f));
				mat->setEmissiveIntensity(1.0f);
			}

			if (cutoutStr == "1")
			{
				mat->setBlendMode(BlendMode::Masked);
				mat->setAlphaCutoff(0.45f);
				mat->setTwoSided(true);
				mat->setCullMode(rhi::CullMode::None);
			}

			if (transmissionStr == "1")
			{
				mat->setTwoSided(true);
				mat->setCullMode(rhi::CullMode::None);
				mat->setTransmission(true);
				mat->setTransmissionFactor(0.65f);
				mat->setTransmissionColor(math::Vector3(0.42f, 0.82f, 0.28f));
			}

			if (clothStr == "1")
			{
				mat->setTwoSided(true);
				mat->setCullMode(rhi::CullMode::None);
				mat->setCloth(true);
				mat->setSheenFactor(0.18f);
				mat->setRoughness(0.80f);
				mat->setNormalScale(0.85f);
			}
			else
			{
				std::string lowerMat = matName;
				std::transform(lowerMat.begin(), lowerMat.end(), lowerMat.begin(),
					[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

				// Match Unity Classic Sponza authored normal scales:
				// Floor: 0.5, Ceiling: 0.5, Flagpoles: 0.5, Details: 0.75, Vase Octagonal: 0.5
				// Soften brick / column relief from harsh 1.0 to 0.80 so walls don't look overly rough or catch
				// blinding light
				if (lowerMat.find("floor") != std::string::npos)
				{
					mat->setNormalScale(0.5f);
					mat->setRoughness(1.45f);
				}
				else if (lowerMat.find("ceiling") != std::string::npos || lowerMat.find("roof") != std::string::npos)
				{
					mat->setNormalScale(0.5f);
				}
				else if (lowerMat.find("detail") != std::string::npos)
				{
					mat->setNormalScale(0.75f);
				}
				else if (lowerMat.find("flagpole") != std::string::npos || lowerMat.find("chain") != std::string::npos)
				{
					mat->setNormalScale(0.5f);
				}
				else if (lowerMat.find("brick") != std::string::npos || lowerMat.find("arch") != std::string::npos ||
						 lowerMat.find("column") != std::string::npos)
				{
					mat->setNormalScale(0.80f);
				}
			}

			if (!roughnessFactorStr.empty())
			{
				if (const auto roughness = parseFloat(roughnessFactorStr)) mat->setRoughness(*roughness);
			}

			if (clothStr != "1")
			{
				std::string lowerMat = matName;
				std::transform(lowerMat.begin(), lowerMat.end(), lowerMat.begin(),
					[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				if (lowerMat.find("vase_hanging") != std::string::npos ||
					lowerMat.find("vasehanging") != std::string::npos || lowerMat.find("chain") != std::string::npos)
				{
					// Dark wrought-iron / blackened bronze look for hanging braziers and chains
					mat->setBaseColor(math::Vector4(0.16f, 0.15f, 0.14f, 1.0f));
					mat->setMetallic(0.85f);
					mat->setRoughness(0.55f);
				}
			}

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
