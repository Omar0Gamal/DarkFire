#pragma once

#include "MeshPrimitives.h"
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>
#include <cmath>
#include <functional>
#include <cctype>

#pragma warning(push)
#pragma warning(disable: 4244 4267 4456 4457 4701 4702)
#include <ufbx.h>
#pragma warning(pop)

namespace Core::Renderer
{
	inline std::string ToLower(std::string_view s)
	{
		std::string result;
		result.reserve(s.size());
		for (char c : s)
		{
			result.push_back(static_cast<char>(::tolower(static_cast<unsigned char>(c))));
		}
		return result;
	}

	inline std::string DeriveTextureStem(const std::string& filename)
	{
		std::filesystem::path p(filename);
		std::string stem = p.stem().string();
		std::string lower = ToLower(stem);

		if (lower.ends_with("_diffuse"))
		{
			stem = stem.substr(0, stem.length() - 8);
		}
		else if (lower.ends_with("_albedo"))
		{
			stem = stem.substr(0, stem.length() - 7);
		}
		else if (lower.ends_with("_basecolor"))
		{
			stem = stem.substr(0, stem.length() - 10);
		}
		return stem;
	}

	inline void ComputeLengyelTangents(MeshData& data, uint32_t subFirstVert, uint32_t startIndexLocation, uint32_t indexCount)
	{
		if (data.vertices.size() <= subFirstVert || indexCount == 0) return;

		std::vector<Math::Vector3> tan1(data.vertices.size() - subFirstVert, Math::Vector3(0.0f, 0.0f, 0.0f));
		std::vector<Math::Vector3> tan2(data.vertices.size() - subFirstVert, Math::Vector3(0.0f, 0.0f, 0.0f));

		size_t triCount = indexCount / 3;
		for (size_t t = 0; t < triCount; ++t)
		{
			uint32_t i0 = data.indices[startIndexLocation + t * 3 + 0];
			uint32_t i1 = data.indices[startIndexLocation + t * 3 + 1];
			uint32_t i2 = data.indices[startIndexLocation + t * 3 + 2];

			const auto& v0 = data.vertices[i0];
			const auto& v1 = data.vertices[i1];
			const auto& v2 = data.vertices[i2];

			Math::Vector3 e1 = v1.position - v0.position;
			Math::Vector3 e2 = v2.position - v0.position;

			float du1 = v1.texcoord.x - v0.texcoord.x;
			float dv1 = v1.texcoord.y - v0.texcoord.y;
			float du2 = v2.texcoord.x - v0.texcoord.x;
			float dv2 = v2.texcoord.y - v0.texcoord.y;

			float detU = du1 * dv2 - du2 * dv1;
			if (std::abs(detU) > 1e-12f)
			{
				float r = 1.0f / detU;
				Math::Vector3 sdir = (e1 * dv2 - e2 * dv1) * r;
				Math::Vector3 tdir = (e2 * du1 - e1 * du2) * r;

				tan1[i0 - subFirstVert] += sdir;
				tan1[i1 - subFirstVert] += sdir;
				tan1[i2 - subFirstVert] += sdir;

				tan2[i0 - subFirstVert] += tdir;
				tan2[i1 - subFirstVert] += tdir;
				tan2[i2 - subFirstVert] += tdir;
			}
		}

		for (size_t i = subFirstVert; i < data.vertices.size(); ++i)
		{
			auto& vert = data.vertices[i];
			const Math::Vector3& norm = vert.normal;
			const Math::Vector3& t = tan1[i - subFirstVert];
			const Math::Vector3& b = tan2[i - subFirstVert];

			if (t.LengthSquared() < 1e-16f)
			{
				Math::Vector3 arbT = (std::abs(norm.y) < 0.99f) ? norm.Cross(Math::Vector3(0.0f, 1.0f, 0.0f)) : norm.Cross(Math::Vector3(1.0f, 0.0f, 0.0f));
				arbT.Normalize();
				vert.tangent = Math::Vector4(arbT.x, arbT.y, arbT.z, 1.0f);
			}
			else
			{
				Math::Vector3 orthoT = t - norm * norm.Dot(t);
				if (orthoT.LengthSquared() > 1e-16f)
				{
					orthoT.Normalize();
				}
				else
				{
					orthoT = (std::abs(norm.y) < 0.99f) ? norm.Cross(Math::Vector3(0.0f, 1.0f, 0.0f)) : norm.Cross(Math::Vector3(1.0f, 0.0f, 0.0f));
					orthoT.Normalize();
				}
				float handedness = (norm.Cross(orthoT).Dot(b) < 0.0f) ? -1.0f : 1.0f;
				vert.tangent = Math::Vector4(orthoT.x, orthoT.y, orthoT.z, handedness);
			}
		}
	}

	inline void ResolveFbxSubmeshMaterial(
		const ufbx_material* mat,
		const std::string& matName,
		const std::function<std::string(const std::string&)>& findInLookup,
		Submesh& sub)
	{
		std::string diffuseFilename;
		if (mat)
		{
			if (mat->fbx.diffuse_color.texture && mat->fbx.diffuse_color.texture->filename.length > 0)
			{
				diffuseFilename = std::filesystem::path(std::string(mat->fbx.diffuse_color.texture->filename.data, mat->fbx.diffuse_color.texture->filename.length)).filename().string();
			}
			else if (mat->pbr.base_color.texture && mat->pbr.base_color.texture->filename.length > 0)
			{
				diffuseFilename = std::filesystem::path(std::string(mat->pbr.base_color.texture->filename.data, mat->pbr.base_color.texture->filename.length)).filename().string();
			}
		}

		std::string normalFilename;
		std::string bumpFilename;
		std::string ambientFilename;
		if (mat)
		{
			if (mat->fbx.normal_map.texture && mat->fbx.normal_map.texture->filename.length > 0)
			{
				normalFilename = std::filesystem::path(std::string(mat->fbx.normal_map.texture->filename.data, mat->fbx.normal_map.texture->filename.length)).filename().string();
			}
			if (mat->fbx.bump.texture && mat->fbx.bump.texture->filename.length > 0)
			{
				bumpFilename = std::filesystem::path(std::string(mat->fbx.bump.texture->filename.data, mat->fbx.bump.texture->filename.length)).filename().string();
			}
			if (mat->fbx.ambient_color.texture && mat->fbx.ambient_color.texture->filename.length > 0)
			{
				ambientFilename = std::filesystem::path(std::string(mat->fbx.ambient_color.texture->filename.data, mat->fbx.ambient_color.texture->filename.length)).filename().string();
			}
		}

		// Packed metal-rough maps exported in the specular slot (Lumberyard/UE convention: G = roughness, B = metalness)
		// and emission maps.
		auto texFile = [](const ufbx_texture* tex) -> std::string {
			if (!tex || tex->filename.length == 0) return "";
			return std::filesystem::path(std::string(tex->filename.data, tex->filename.length)).filename().string();
		};
		std::string specularFilename = mat ? texFile(mat->fbx.specular_color.texture) : "";
		std::string emissiveFilename = mat ? texFile(mat->fbx.emission_color.texture) : "";

		std::string stem;
		if (!diffuseFilename.empty()) stem = DeriveTextureStem(diffuseFilename);
		else if (!matName.empty()) stem = DeriveTextureStem(matName);

		std::string albedoFull;
		if (!diffuseFilename.empty()) albedoFull = findInLookup(diffuseFilename);
		if (albedoFull.empty() && !stem.empty())
		{
			albedoFull = findInLookup(stem + "_Albedo.png");
			if (albedoFull.empty()) albedoFull = findInLookup(stem + "_diffuse.png");
			if (albedoFull.empty()) albedoFull = findInLookup(stem + "_albedo.png");
			if (albedoFull.empty()) albedoFull = findInLookup(stem + "_Diffuse.png");
		}

		std::string normalFull;
		if (!normalFilename.empty()) normalFull = findInLookup(normalFilename);
		if (normalFull.empty() && !bumpFilename.empty()) normalFull = findInLookup(bumpFilename);
		if (normalFull.empty() && !stem.empty())
		{
			normalFull = findInLookup(stem + "_Normal.png");
			if (normalFull.empty()) normalFull = findInLookup(stem + "_normal.png");
			if (normalFull.empty()) normalFull = findInLookup(stem + "_ddn.png");
		}

		std::string roughnessFull;
		if (!stem.empty())
		{
			roughnessFull = findInLookup(stem + "_Roughness.png");
			if (roughnessFull.empty()) roughnessFull = findInLookup(stem + "_roughness.png");
			if (roughnessFull.empty())
			{
				std::string lowerStem = ToLower(stem);
				if (lowerStem.starts_with("sponza_curtain_")) roughnessFull = findInLookup("sponza_curtain_roughness.png");
				else if (lowerStem.starts_with("sponza_fabric_")) roughnessFull = findInLookup("sponza_fabric_roughness.png");
			}
		}

		std::string metallicFull;
		if (!ambientFilename.empty() && ToLower(ambientFilename).find("metallic") != std::string::npos)
		{
			metallicFull = findInLookup(ambientFilename);
		}
		if (metallicFull.empty() && !stem.empty())
		{
			metallicFull = findInLookup(stem + "_Metallic.png");
			if (metallicFull.empty()) metallicFull = findInLookup(stem + "_metallic.png");
			if (metallicFull.empty())
			{
				std::string lowerStem = ToLower(stem);
				if (lowerStem.starts_with("sponza_curtain_")) metallicFull = findInLookup("sponza_curtain_metallic.png");
				else if (lowerStem.starts_with("sponza_fabric_")) metallicFull = findInLookup("sponza_fabric_metallic.png");
			}
		}

		std::string checkStr = ToLower(stem) + " " + ToLower(matName);
		bool isFoliage = (checkStr.find("plant") != std::string::npos ||
		                  checkStr.find("thorn") != std::string::npos ||
		                  checkStr.find("leaf") != std::string::npos ||
		                  checkStr.find("leaves") != std::string::npos ||
		                  checkStr.find("foliage") != std::string::npos ||
		                  checkStr.find("ivy") != std::string::npos ||
		                  checkStr.find("vegetation") != std::string::npos ||
		                  checkStr.find("branch") != std::string::npos ||
		                  checkStr.find("bush") != std::string::npos ||
		                  checkStr.find("grass") != std::string::npos ||
		                  checkStr.find("tree") != std::string::npos);

		bool isCutout = isFoliage ||
		                (checkStr.find("chain") != std::string::npos ||
		                 checkStr.find("cutout") != std::string::npos ||
		                 checkStr.find("alpha") != std::string::npos);

		bool isCloth = (checkStr.find("curtain") != std::string::npos ||
		                checkStr.find("fabric") != std::string::npos ||
		                checkStr.find("cloth") != std::string::npos ||
		                (checkStr.find("flag") != std::string::npos && checkStr.find("flagpole") == std::string::npos) ||
		                checkStr.find("banner") != std::string::npos ||
		                checkStr.find("tapestry") != std::string::npos ||
		                checkStr.find("drape") != std::string::npos);

		std::string metalRoughFull;
		if (roughnessFull.empty() && metallicFull.empty() && !specularFilename.empty())
		{
			metalRoughFull = findInLookup(specularFilename);
		}
		std::string emissiveFull = emissiveFilename.empty() ? "" : findInLookup(emissiveFilename);

		sub.isAlphaCutout = isCutout;
		sub.isCloth = isCloth;
		std::string matPath = "fbx_mat:" + matName +
			"|albedo=" + albedoFull +
			"|normal=" + normalFull +
			"|roughness=" + roughnessFull +
			"|metallic=" + metallicFull +
			"|cutout=" + (isCutout ? "1" : "0");

		if (!metalRoughFull.empty()) matPath += "|metalrough=" + metalRoughFull;
		if (!emissiveFull.empty()) matPath += "|emissive=" + emissiveFull;
		if (isFoliage) matPath += "|transmission=1";
		if (isCloth) matPath += "|cloth=1";
		sub.defaultMaterialPath = std::move(matPath);
	}

	inline void MergeSubmeshesByMaterial(MeshData& data)
	{
		if (data.submeshes.size() <= 1) return;

		struct MatGroup
		{
			std::string name;
			std::string defaultMaterialPath;
			bool isAlphaCutout = false;
			bool isCloth = false;
			Math::Vector3 minPt{ 1e30f, 1e30f, 1e30f };
			Math::Vector3 maxPt{ -1e30f, -1e30f, -1e30f };
			std::vector<uint32_t> mergedIndices;
		};

		std::vector<MatGroup> groups;
		std::unordered_map<std::string, size_t> groupMap;

		for (const auto& sub : data.submeshes)
		{
			if (sub.indexCount == 0) continue;
			std::string key = (sub.isAlphaCutout ? "1|" : "0|") + sub.defaultMaterialPath;
			size_t gIdx = 0;
			auto it = groupMap.find(key);
			if (it == groupMap.end())
			{
				gIdx = groups.size();
				groupMap[key] = gIdx;
				MatGroup g{};
				g.name = sub.name;
				g.defaultMaterialPath = sub.defaultMaterialPath;
				g.isAlphaCutout = sub.isAlphaCutout;
				g.isCloth = sub.isCloth;
				groups.push_back(std::move(g));
			}
			else
			{
				gIdx = it->second;
			}

			auto& g = groups[gIdx];
			Math::Vector3 sMin(
				sub.localBounds.Center.x - sub.localBounds.Extents.x,
				sub.localBounds.Center.y - sub.localBounds.Extents.y,
				sub.localBounds.Center.z - sub.localBounds.Extents.z);
			Math::Vector3 sMax(
				sub.localBounds.Center.x + sub.localBounds.Extents.x,
				sub.localBounds.Center.y + sub.localBounds.Extents.y,
				sub.localBounds.Center.z + sub.localBounds.Extents.z);
			g.minPt = Math::Vector3::Min(g.minPt, sMin);
			g.maxPt = Math::Vector3::Max(g.maxPt, sMax);

			auto startIt = data.indices.begin() + sub.startIndexLocation;
			auto endIt = startIt + sub.indexCount;
			g.mergedIndices.insert(g.mergedIndices.end(), startIt, endIt);
		}

		std::stable_sort(groups.begin(), groups.end(), [](const MatGroup& a, const MatGroup& b) {
			return (!a.isAlphaCutout && b.isAlphaCutout);
		});

		std::vector<uint32_t> reorderedIndices;
		reorderedIndices.reserve(data.indices.size());
		std::vector<Submesh> mergedSubmeshes;
		mergedSubmeshes.reserve(groups.size());

		for (auto& g : groups)
		{
			if (g.mergedIndices.empty()) continue;
			Submesh merged{};
			merged.name = g.name;
			merged.defaultMaterialPath = g.defaultMaterialPath;
			merged.isAlphaCutout = g.isAlphaCutout;
			merged.isCloth = g.isCloth;
			merged.startIndexLocation = static_cast<uint32_t>(reorderedIndices.size());
			merged.indexCount = static_cast<uint32_t>(g.mergedIndices.size());
			merged.baseVertexLocation = 0;
			merged.localBounds.Center = (g.minPt + g.maxPt) * 0.5f;
			merged.localBounds.Extents = (g.maxPt - g.minPt) * 0.5f;

			reorderedIndices.insert(reorderedIndices.end(), g.mergedIndices.begin(), g.mergedIndices.end());
			mergedSubmeshes.push_back(std::move(merged));
		}

		uint32_t opaqueIdxCount = 0;
		for (const auto& sub : mergedSubmeshes)
		{
			if (sub.isAlphaCutout) break;
			opaqueIdxCount += sub.indexCount;
		}
		data.shadowOpaqueStartIndex = 0;
		data.shadowOpaqueIndexCount = opaqueIdxCount;

		data.indices = std::move(reorderedIndices);
		data.submeshes = std::move(mergedSubmeshes);
	}
}
