#pragma once

#include "MeshPrimitives.h"
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <cctype>

#pragma warning(push)
#pragma warning(disable : 4244 4267 4456 4457 4701 4702)
#include <ufbx.h>
#pragma warning(pop)

namespace df::renderer
{
	inline std::string toLower(std::string_view s)
	{
		std::string result;
		result.reserve(s.size());
		for (char c : s)
		{
			result.push_back(static_cast<char>(::tolower(static_cast<unsigned char>(c))));
		}
		return result;
	}

	inline std::string deriveTextureStem(const std::string& filename)
	{
		std::filesystem::path p(filename);
		std::string stem = p.stem().string();
		std::string lower = toLower(stem);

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

	inline void computeLengyelTangents(MeshData& data, uint32_t subFirstVert, uint32_t startIndexLocation,
		uint32_t indexCount)
	{
		if (data.vertices.size() <= subFirstVert || indexCount == 0) return;

		std::vector<math::Vector3> tan1(data.vertices.size() - subFirstVert, math::Vector3(0.0f, 0.0f, 0.0f));
		std::vector<math::Vector3> tan2(data.vertices.size() - subFirstVert, math::Vector3(0.0f, 0.0f, 0.0f));

		size_t triCount = indexCount / 3;
		for (size_t t = 0; t < triCount; ++t)
		{
			uint32_t i0 = data.indices[startIndexLocation + t * 3 + 0];
			uint32_t i1 = data.indices[startIndexLocation + t * 3 + 1];
			uint32_t i2 = data.indices[startIndexLocation + t * 3 + 2];

			const auto& v0 = data.vertices[i0];
			const auto& v1 = data.vertices[i1];
			const auto& v2 = data.vertices[i2];

			math::Vector3 e1 = v1.position - v0.position;
			math::Vector3 e2 = v2.position - v0.position;

			float du1 = v1.texcoord.x - v0.texcoord.x;
			float dv1 = v1.texcoord.y - v0.texcoord.y;
			float du2 = v2.texcoord.x - v0.texcoord.x;
			float dv2 = v2.texcoord.y - v0.texcoord.y;

			float detU = du1 * dv2 - du2 * dv1;
			if (std::abs(detU) > 1e-12f)
			{
				float r = 1.0f / detU;
				math::Vector3 sdir = (e1 * dv2 - e2 * dv1) * r;
				math::Vector3 tdir = (e2 * du1 - e1 * du2) * r;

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
			const math::Vector3& norm = vert.normal;
			const math::Vector3& t = tan1[i - subFirstVert];
			const math::Vector3& b = tan2[i - subFirstVert];

			if (t.LengthSquared() < 1e-16f)
			{
				math::Vector3 arbT = (std::abs(norm.y) < 0.99f) ? norm.Cross(math::Vector3(0.0f, 1.0f, 0.0f))
																: norm.Cross(math::Vector3(1.0f, 0.0f, 0.0f));
				arbT.Normalize();
				vert.tangent = math::Vector4(arbT.x, arbT.y, arbT.z, 1.0f);
			}
			else
			{
				math::Vector3 orthoT = t - norm * norm.Dot(t);
				if (orthoT.LengthSquared() > 1e-16f)
				{
					orthoT.Normalize();
				}
				else
				{
					orthoT = (std::abs(norm.y) < 0.99f) ? norm.Cross(math::Vector3(0.0f, 1.0f, 0.0f))
														: norm.Cross(math::Vector3(1.0f, 0.0f, 0.0f));
					orthoT.Normalize();
				}
				float handedness = (norm.Cross(orthoT).Dot(b) < 0.0f) ? -1.0f : 1.0f;
				vert.tangent = math::Vector4(orthoT.x, orthoT.y, orthoT.z, handedness);
			}
		}
	}

	inline bool fbxTextureHasFile(const ufbx_texture* tex)
	{
		return tex && tex->filename.length > 0;
	}

	// File name (no directories) of an FBX texture reference; empty when there is none.
	inline std::string fbxTextureFileName(const ufbx_texture* tex)
	{
		if (!fbxTextureHasFile(tex)) return "";
		return std::filesystem::path(std::string(tex->filename.data, tex->filename.length)).filename().string();
	}

	// First "<stem><suffix>" the lookup knows, or empty.
	inline std::string findStemVariant(const std::function<std::string(const std::string&)>& findInLookup,
		const std::string& stem, std::initializer_list<const char*> suffixes)
	{
		for (const char* suffix : suffixes)
		{
			std::string found = findInLookup(stem + suffix);
			if (!found.empty()) return found;
		}
		return "";
	}

	// Sponza curtains and fabrics share one roughness / metallic map per family.
	inline std::string findSponzaFamilyMap(const std::function<std::string(const std::string&)>& findInLookup,
		const std::string& stem, const char* kind)
	{
		const std::string lowerStem = toLower(stem);
		if (lowerStem.starts_with("sponza_curtain_"))
			return findInLookup(std::string("sponza_curtain_") + kind + ".png");
		if (lowerStem.starts_with("sponza_fabric_")) return findInLookup(std::string("sponza_fabric_") + kind + ".png");
		return "";
	}

	struct FbxSurfaceClass
	{
		bool isFoliage = false;
		bool isCutout = false;
		bool isCloth = false;
	};

	// Guesses foliage / alpha-cutout / cloth from words in the texture stem and material name.
	inline FbxSurfaceClass classifyFbxSurface(const std::string& stem, const std::string& matName)
	{
		const std::string checkStr = toLower(stem) + " " + toLower(matName);
		const auto has = [&](const char* word) { return checkStr.find(word) != std::string::npos; };
		FbxSurfaceClass c;
		c.isFoliage = has("plant") || has("thorn") || has("leaf") || has("leaves") || has("foliage") || has("ivy") ||
					  has("vegetation") || has("branch") || has("bush") || has("grass") || has("tree");
		c.isCutout = c.isFoliage || has("chain") || has("cutout") || has("alpha");
		c.isCloth = has("curtain") || has("fabric") || has("cloth") || (has("flag") && !has("flagpole")) ||
					has("banner") || has("tapestry") || has("drape");
		return c;
	}

	// Resolves the submesh's textures (by FBX reference, then by "<stem>_<Kind>.png" naming) and encodes them in
	// an "fbx_mat:" key for SceneRenderer::createFbxMaterial.
	inline void resolveFbxSubmeshMaterial(const ufbx_material* mat, const std::string& matName,
		const std::function<std::string(const std::string&)>& findInLookup, Submesh& sub)
	{
		std::string diffuseFilename;
		std::string normalFilename;
		std::string bumpFilename;
		std::string ambientFilename;
		std::string specularFilename;
		std::string emissiveFilename;
		if (mat)
		{
			const ufbx_texture* diffuseTex = fbxTextureHasFile(mat->fbx.diffuse_color.texture)
												 ? mat->fbx.diffuse_color.texture
												 : mat->pbr.base_color.texture;
			diffuseFilename = fbxTextureFileName(diffuseTex);
			normalFilename = fbxTextureFileName(mat->fbx.normal_map.texture);
			bumpFilename = fbxTextureFileName(mat->fbx.bump.texture);
			ambientFilename = fbxTextureFileName(mat->fbx.ambient_color.texture);
			// Packed metal-rough maps exported in the specular slot (Lumberyard/UE convention: G = roughness, B =
			// metalness) and emission maps.
			specularFilename = fbxTextureFileName(mat->fbx.specular_color.texture);
			emissiveFilename = fbxTextureFileName(mat->fbx.emission_color.texture);
		}

		std::string stem;
		if (!diffuseFilename.empty()) stem = deriveTextureStem(diffuseFilename);
		else if (!matName.empty()) stem = deriveTextureStem(matName);

		std::string albedoFull;
		if (!diffuseFilename.empty()) albedoFull = findInLookup(diffuseFilename);
		if (albedoFull.empty() && !stem.empty())
			albedoFull =
				findStemVariant(findInLookup, stem, {"_Albedo.png", "_diffuse.png", "_albedo.png", "_Diffuse.png"});

		std::string normalFull;
		if (!normalFilename.empty()) normalFull = findInLookup(normalFilename);
		if (normalFull.empty() && !bumpFilename.empty()) normalFull = findInLookup(bumpFilename);
		if (normalFull.empty() && !stem.empty())
			normalFull = findStemVariant(findInLookup, stem, {"_Normal.png", "_normal.png", "_ddn.png"});

		std::string roughnessFull;
		if (!stem.empty())
		{
			roughnessFull = findStemVariant(findInLookup, stem, {"_Roughness.png", "_roughness.png"});
			if (roughnessFull.empty()) roughnessFull = findSponzaFamilyMap(findInLookup, stem, "roughness");
		}

		std::string metallicFull;
		if (!ambientFilename.empty() && toLower(ambientFilename).find("metallic") != std::string::npos)
		{
			metallicFull = findInLookup(ambientFilename);
		}
		if (metallicFull.empty() && !stem.empty())
		{
			metallicFull = findStemVariant(findInLookup, stem, {"_Metallic.png", "_metallic.png"});
			if (metallicFull.empty()) metallicFull = findSponzaFamilyMap(findInLookup, stem, "metallic");
		}

		const FbxSurfaceClass surface = classifyFbxSurface(stem, matName);

		std::string metalRoughFull;
		if (roughnessFull.empty() && metallicFull.empty() && !specularFilename.empty())
		{
			metalRoughFull = findInLookup(specularFilename);
		}
		std::string emissiveFull = emissiveFilename.empty() ? "" : findInLookup(emissiveFilename);

		sub.isAlphaCutout = surface.isCutout;
		sub.isCloth = surface.isCloth;
		std::string matPath = "fbx_mat:" + matName + "|albedo=" + albedoFull + "|normal=" + normalFull +
							  "|roughness=" + roughnessFull + "|metallic=" + metallicFull +
							  "|cutout=" + (surface.isCutout ? "1" : "0");

		if (!metalRoughFull.empty()) matPath += "|metalrough=" + metalRoughFull;
		if (!emissiveFull.empty()) matPath += "|emissive=" + emissiveFull;
		if (surface.isFoliage) matPath += "|transmission=1";
		if (surface.isCloth) matPath += "|cloth=1";
		sub.defaultMaterialPath = std::move(matPath);
	}

	inline void mergeSubmeshesByMaterial(MeshData& data)
	{
		if (data.submeshes.size() <= 1) return;

		struct MatGroup
		{
			std::string name;
			std::string defaultMaterialPath;
			bool isAlphaCutout = false;
			bool isCloth = false;
			math::Vector3 minPt{1e30f, 1e30f, 1e30f};
			math::Vector3 maxPt{-1e30f, -1e30f, -1e30f};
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
			math::Vector3 sMin(sub.localBounds.Center.x - sub.localBounds.Extents.x,
				sub.localBounds.Center.y - sub.localBounds.Extents.y,
				sub.localBounds.Center.z - sub.localBounds.Extents.z);
			math::Vector3 sMax(sub.localBounds.Center.x + sub.localBounds.Extents.x,
				sub.localBounds.Center.y + sub.localBounds.Extents.y,
				sub.localBounds.Center.z + sub.localBounds.Extents.z);
			g.minPt = math::Vector3::Min(g.minPt, sMin);
			g.maxPt = math::Vector3::Max(g.maxPt, sMax);

			auto startIt = data.indices.begin() + sub.startIndexLocation;
			auto endIt = startIt + sub.indexCount;
			g.mergedIndices.insert(g.mergedIndices.end(), startIt, endIt);
		}

		std::stable_sort(groups.begin(), groups.end(),
			[](const MatGroup& a, const MatGroup& b) { return (!a.isAlphaCutout && b.isAlphaCutout); });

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
