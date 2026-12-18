#include "MeshPrimitives.h"
#include "Engine/Core/Log/Log.h"
#include "Engine/Core/VFS/AssetPathResolver.h"

#pragma warning(push)
#pragma warning(disable : 4244 4267 4456 4457 4701 4702)
#include <ufbx.h>
#pragma warning(pop)

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "FbxMeshLoaderInternal.h"

namespace df::renderer
{
	namespace
	{
		// Loads the FBX from the VFS or disk; resolvedPath is updated to the file actually opened.
		ufbx_scene* loadUfbxScene(const std::string& filePath, const std::optional<ResolvedAsset>& resolved,
			std::string& resolvedPath, std::vector<uint8_t>& fbxBytes)
		{
			ufbx_load_opts opts{};
			opts.target_axes = ufbx_axes_left_handed_y_up;
			opts.target_unit_meters = 1.0f;
			ufbx_error error{};
			ufbx_scene* scene = nullptr;

			if (resolved.has_value() && resolved->isVFS)
			{
				auto binRes = df::AssetPathResolver::readBinary(filePath);
				if (binRes.isOk())
				{
					fbxBytes = std::move(binRes.value());
					scene = ufbx_load_memory(fbxBytes.data(), fbxBytes.size(), &opts, &error);
				}
				else
				{
					DF_LOG_ERROR("Renderer", "Failed to read binary VFS FBX asset '{}': {}", filePath, binRes.error());
				}
			}
			else
			{
				if (resolved.has_value() && !resolved->isVFS)
				{
					resolvedPath = resolved->physicalPath.string();
				}
				else if (!std::filesystem::exists(resolvedPath))
				{
					if (std::filesystem::exists("Assets/" + filePath))
					{
						resolvedPath = "Assets/" + filePath;
					}
					else if (std::filesystem::exists("Templates/GraphicsTest3D/Assets/Models/Sponza/" +
													 std::filesystem::path(filePath).filename().string()))
					{
						resolvedPath = "Templates/GraphicsTest3D/Assets/Models/Sponza/" +
									   std::filesystem::path(filePath).filename().string();
					}
				}
				scene = ufbx_load_file(resolvedPath.c_str(), &opts, &error);
			}

			if (!scene)
			{
				DF_LOG_ERROR("Renderer", "ufbx load failed for '{}': {}", filePath, error.description.data);
			}
			return scene;
		}

		// Finds texture files referenced by the FBX: next to it (recursively), then through the VFS.
		struct FbxTextureLocator
		{
			std::unordered_map<std::string, std::string> dirLookup;
			std::string parentVirtualDir;

			std::string operator()(const std::string& name) const
			{
				if (name.empty()) return "";
				auto it = dirLookup.find(toLower(name));
				if (it != dirLookup.end()) return it->second;

				std::string candidate = parentVirtualDir.empty() ? name : (parentVirtualDir + "/" + name);
				auto vfsRes = df::AssetPathResolver::resolve(candidate);
				if (vfsRes.has_value())
				{
					return candidate;
				}

				std::filesystem::path candPath(candidate);
				const std::string extLower = toLower(candPath.extension().string());
				if (extLower == ".png" || extLower == ".jpg" || extLower == ".jpeg" || extLower == ".tga" ||
					extLower == ".bmp")
				{
					candPath.replace_extension(".dds");
					const std::string ddsCand = candPath.generic_string();
					if (df::AssetPathResolver::resolve(ddsCand).has_value())
					{
						return ddsCand;
					}
				}
				return "";
			}
		};

		FbxTextureLocator makeTextureLocator(const std::string& filePath, const std::optional<ResolvedAsset>& resolved,
			const std::string& resolvedPath)
		{
			FbxTextureLocator locator;
			std::string& parentVirtualDir = locator.parentVirtualDir;
			auto& dirLookup = locator.dirLookup;
			std::filesystem::path resolvedP(resolvedPath);
			std::filesystem::path fbxDir = resolvedP.parent_path();
			std::string assetParent = std::filesystem::path(filePath).parent_path().generic_string();
			parentVirtualDir = (resolved.has_value() && resolved->isVFS)
								   ? std::filesystem::path(resolved->virtualPath).parent_path().generic_string()
								   : assetParent;
			while (parentVirtualDir.starts_with("/"))
			{
				parentVirtualDir = parentVirtualDir.substr(1);
			}
			if (parentVirtualDir.empty())
			{
				parentVirtualDir = assetParent;
				while (parentVirtualDir.starts_with("/"))
				{
					parentVirtualDir = parentVirtualDir.substr(1);
				}
			}

			if (!resolvedPath.empty() && std::filesystem::exists(fbxDir))
			{
				// Recursive: many scenes keep textures in a subfolder next to the FBX (e.g. Textures/).
				std::error_code iterEc;
				for (const auto& entry : std::filesystem::recursive_directory_iterator(fbxDir, iterEc))
				{
					if (entry.is_regular_file())
					{
						std::string fname = entry.path().filename().string();
						std::string lowerFname = toLower(fname);
						std::string relInDir = std::filesystem::relative(entry.path(), fbxDir, iterEc).generic_string();
						std::string relativePath = assetParent.empty() ? relInDir : (assetParent + "/" + relInDir);
						dirLookup.emplace(lowerFname, relativePath); // files next to the FBX win over nested ones
					}
				}
			}
			return locator;
		}

		ufbx_matrix normalMatrixFor(const ufbx_node* node)
		{
			ufbx_matrix normMat = ufbx_matrix_for_normals(&node->geometry_to_world);
			{
				// ufbx_matrix_for_normals computes the unnormalized 3x3 cofactor matrix whose
				// entries scale by s^2 (e.g. 1e-4 for 0.01 cm-to-m FBX node scale), causing
				// LengthSquared() to be ~1e-8. Rescale normMat so transformed normals stay O(1).
				double c0 = normMat.m00 * normMat.m00 + normMat.m10 * normMat.m10 + normMat.m20 * normMat.m20;
				double c1 = normMat.m01 * normMat.m01 + normMat.m11 * normMat.m11 + normMat.m21 * normMat.m21;
				double c2 = normMat.m02 * normMat.m02 + normMat.m12 * normMat.m12 + normMat.m22 * normMat.m22;
				double maxColSq = std::max({c0, c1, c2});
				if (maxColSq > 1e-30)
				{
					ufbx_real invScale = static_cast<ufbx_real>(1.0 / std::sqrt(maxColSq));
					for (size_t k = 0; k < 9; ++k)
					{
						normMat.v[k] *= invScale;
					}
				}
			}
			return normMat;
		}

		VertexMesh buildFbxVertex(const ufbx_mesh* mesh, const ufbx_node* node, const ufbx_matrix& normMat,
			uint32_t corner)
		{
			VertexMesh v{};

			ufbx_vec3 pos = mesh->vertex_position[corner];
			ufbx_vec3 worldPos = ufbx_transform_position(&node->geometry_to_world, pos);
			v.position = math::Vector3(static_cast<float>(worldPos.x), static_cast<float>(worldPos.y),
				static_cast<float>(worldPos.z));

			if (mesh->vertex_normal.exists)
			{
				ufbx_vec3 norm = mesh->vertex_normal[corner];
				ufbx_vec3 worldNorm = ufbx_transform_direction(&normMat, norm);
				math::Vector3 nVec(static_cast<float>(worldNorm.x), static_cast<float>(worldNorm.y),
					static_cast<float>(worldNorm.z));
				if (nVec.LengthSquared() > 1e-20f) nVec.Normalize();
				else nVec = math::Vector3(0.0f, 1.0f, 0.0f);
				v.normal = nVec;
			}
			else
			{
				v.normal = math::Vector3(0.0f, 1.0f, 0.0f);
			}

			if (mesh->vertex_uv.exists)
			{
				ufbx_vec2 uv = mesh->vertex_uv[corner];
				v.texcoord = math::Vector2(static_cast<float>(uv.x), 1.0f - static_cast<float>(uv.y));
			}
			else
			{
				v.texcoord = math::Vector2(0.0f, 0.0f);
			}

			if (mesh->vertex_tangent.exists)
			{
				ufbx_vec3 tan = mesh->vertex_tangent[corner];
				ufbx_vec3 worldTan = ufbx_transform_direction(&node->geometry_to_world, tan);
				math::Vector3 tanVec(static_cast<float>(worldTan.x), static_cast<float>(worldTan.y),
					static_cast<float>(worldTan.z));
				if (tanVec.LengthSquared() > 1e-20f) tanVec.Normalize();
				else
					tanVec = (std::abs(v.normal.y) < 0.99f) ? v.normal.Cross(math::Vector3(0.0f, 1.0f, 0.0f))
															: v.normal.Cross(math::Vector3(1.0f, 0.0f, 0.0f));

				math::Vector3 orthoTan = tanVec - v.normal * v.normal.Dot(tanVec);
				if (orthoTan.LengthSquared() > 1e-12f)
				{
					orthoTan.Normalize();
					tanVec = orthoTan;
				}
				else
				{
					tanVec = (std::abs(v.normal.y) < 0.99f) ? v.normal.Cross(math::Vector3(0.0f, 1.0f, 0.0f))
															: v.normal.Cross(math::Vector3(1.0f, 0.0f, 0.0f));
					tanVec.Normalize();
				}

				float handedness = 1.0f;
				if (mesh->vertex_bitangent.exists)
				{
					ufbx_vec3 bitan = mesh->vertex_bitangent[corner];
					ufbx_vec3 worldBitan = ufbx_transform_direction(&node->geometry_to_world, bitan);
					math::Vector3 bitanVec(static_cast<float>(worldBitan.x), static_cast<float>(worldBitan.y),
						static_cast<float>(worldBitan.z));
					if (v.normal.Cross(tanVec).Dot(bitanVec) < 0.0f)
					{
						handedness = -1.0f;
					}
				}
				v.tangent = math::Vector4(tanVec.x, tanVec.y, tanVec.z, handedness);
			}
			else
			{
				v.tangent = math::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
			}

			v.color = math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
			return v;
		}

		// Lengyel tangent accumulation for a submesh whose file has no tangents.
		void generateMissingTangents(MeshData& data, const Submesh& sub, uint32_t subFirstVert)
		{
			std::vector<math::Vector3> tan1(data.vertices.size() - subFirstVert, math::Vector3(0.0f, 0.0f, 0.0f));
			std::vector<math::Vector3> tan2(data.vertices.size() - subFirstVert, math::Vector3(0.0f, 0.0f, 0.0f));

			size_t triCount = sub.indexCount / 3;
			for (size_t t = 0; t < triCount; ++t)
			{
				uint32_t i0 = data.indices[sub.startIndexLocation + t * 3 + 0];
				uint32_t i1 = data.indices[sub.startIndexLocation + t * 3 + 1];
				uint32_t i2 = data.indices[sub.startIndexLocation + t * 3 + 2];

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

		void appendFbxMaterialPart(MeshData& data, const ufbx_node* node, const ufbx_mesh* mesh,
			const ufbx_mesh_part& part, bool flipWinding, const ufbx_matrix& normMat,
			const FbxTextureLocator& findInLookup)
		{
			Submesh sub{};
			sub.startIndexLocation = static_cast<uint32_t>(data.indices.size());
			sub.baseVertexLocation = 0;

			const ufbx_material* mat =
				(part.index < node->materials.count) ? node->materials.data[part.index] : nullptr;
			std::string matName =
				mat ? std::string(mat->name.data, mat->name.length) : ("submesh_" + std::to_string(part.index));
			sub.name = matName;

			std::vector<uint32_t> triIndices(mesh->max_face_triangles * 3);
			std::vector<uint32_t> partVertexMap(mesh->num_indices, UINT32_MAX);
			math::Vector3 subMin(1e30f, 1e30f, 1e30f);
			math::Vector3 subMax(-1e30f, -1e30f, -1e30f);
			uint32_t subFirstVert = static_cast<uint32_t>(data.vertices.size());

			for (size_t fi = 0; fi < part.face_indices.count; ++fi)
			{
				uint32_t faceIndex = part.face_indices.data[fi];
				ufbx_face face = mesh->faces.data[faceIndex];
				uint32_t numTris = ufbx_triangulate_face(triIndices.data(), triIndices.size(), mesh, face);

				for (uint32_t t = 0; t < numTris; ++t)
				{
					uint32_t c0 = triIndices[t * 3 + 0];
					uint32_t c1 = flipWinding ? triIndices[t * 3 + 2] : triIndices[t * 3 + 1];
					uint32_t c2 = flipWinding ? triIndices[t * 3 + 1] : triIndices[t * 3 + 2];

					uint32_t triCorners[3] = {c0, c1, c2};
					for (uint32_t corner : triCorners)
					{
						if (partVertexMap[corner] != UINT32_MAX)
						{
							data.indices.push_back(partVertexMap[corner]);
						}
						else
						{
							VertexMesh v = buildFbxVertex(mesh, node, normMat, corner);
							subMin = math::Vector3::Min(subMin, v.position);
							subMax = math::Vector3::Max(subMax, v.position);

							uint32_t newIndex = static_cast<uint32_t>(data.vertices.size());
							data.vertices.push_back(v);
							partVertexMap[corner] = newIndex;
							data.indices.push_back(newIndex);
						}
					}
				}
			}

			sub.indexCount = static_cast<uint32_t>(data.indices.size()) - sub.startIndexLocation;
			if (sub.indexCount == 0) return;

			sub.localBounds.Center = (subMin + subMax) * 0.5f;
			sub.localBounds.Extents = (subMax - subMin) * 0.5f;

			// Generate missing tangents via Lengyel's accumulation if tangent not in file
			if (!mesh->vertex_tangent.exists && data.vertices.size() > subFirstVert)
			{
				generateMissingTangents(data, sub, subFirstVert);
			}

			resolveFbxSubmeshMaterial(mat, matName, findInLookup, sub);
			data.submeshes.push_back(sub);
		}

		// Scenes authored in centimetres come out about 100x too large; scale them to metres.
		void normalizeUnitsAndBounds(MeshData& data)
		{
			math::Vector3 overallMin(1e30f, 1e30f, 1e30f);
			math::Vector3 overallMax(-1e30f, -1e30f, -1e30f);
			for (const auto& v : data.vertices)
			{
				overallMin = math::Vector3::Min(overallMin, v.position);
				overallMax = math::Vector3::Max(overallMax, v.position);
			}

			if ((overallMax - overallMin).Length() > 400.0f)
			{
				overallMin *= 0.01f;
				overallMax *= 0.01f;
				for (auto& v : data.vertices)
				{
					v.position *= 0.01f;
				}
				for (auto& sub : data.submeshes)
				{
					sub.localBounds.Center.x *= 0.01f;
					sub.localBounds.Center.y *= 0.01f;
					sub.localBounds.Center.z *= 0.01f;
					sub.localBounds.Extents.x *= 0.01f;
					sub.localBounds.Extents.y *= 0.01f;
					sub.localBounds.Extents.z *= 0.01f;
				}
			}

			data.localBounds.Center = (overallMin + overallMax) * 0.5f;
			data.localBounds.Extents = (overallMax - overallMin) * 0.5f;
		}
	}

	MeshData loadFbxMesh(const std::string& filePath)
	{
		DF_PROFILE_SCOPE("LoadFbxMesh");
		std::string resolvedPath = filePath;
		auto resolved = df::AssetPathResolver::resolve(filePath);
		std::vector<uint8_t> fbxBytes;
		ufbx_scene* scene = loadUfbxScene(filePath, resolved, resolvedPath, fbxBytes);
		if (!scene) return createCubeMesh(1.0f);

		const FbxTextureLocator findInLookup = makeTextureLocator(filePath, resolved, resolvedPath);

		MeshData data;

		for (size_t n = 0; n < scene->nodes.count; ++n)
		{
			const ufbx_node* node = scene->nodes.data[n];
			if (!node || !node->mesh) continue;

			const ufbx_mesh* mesh = node->mesh;
			ufbx_real det = ufbx_matrix_determinant(&node->geometry_to_world);
			bool flipWinding = (det < 0.0f) ^ mesh->reversed_winding;
			const ufbx_matrix normMat = normalMatrixFor(node);

			for (size_t p = 0; p < mesh->material_parts.count; ++p)
			{
				const ufbx_mesh_part& part = mesh->material_parts.data[p];
				if (part.num_triangles == 0) continue;

				appendFbxMaterialPart(data, node, mesh, part, flipWinding, normMat, findInLookup);
			}
		}

		if (data.vertices.empty())
		{
			ufbx_free_scene(scene);
			return createCubeMesh(1.0f);
		}

		normalizeUnitsAndBounds(data);

		mergeSubmeshesByMaterial(data);

		generateMeshLODs(data);

		ufbx_free_scene(scene);
		return data;
	}
}
