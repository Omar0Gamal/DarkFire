#include "MeshPrimitives.h"
#include "Engine/Core/VFS/AssetPathResolver.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Core::Renderer
{
	static constexpr float M_PI_F = 3.14159265358979323846f;

	static std::string ToLower(std::string_view s)
	{
		std::string result;
		result.reserve(s.size());
		for (char c : s)
		{
			result.push_back(static_cast<char>(::tolower(static_cast<unsigned char>(c))));
		}
		return result;
	}

	void ComputeLocalBounds(MeshData& data)
	{
		if (data.vertices.empty())
		{
			data.localBounds = Math::BoundingBox();
			return;
		}

		Math::Vector3 bMin(1e30f, 1e30f, 1e30f);
		Math::Vector3 bMax(-1e30f, -1e30f, -1e30f);
		for (const auto& v : data.vertices)
		{
			bMin = Math::Vector3::Min(bMin, v.position);
			bMax = Math::Vector3::Max(bMax, v.position);
		}
		data.localBounds.Center = (bMin + bMax) * 0.5f;
		data.localBounds.Extents = (bMax - bMin) * 0.5f;
	}

	MeshData CreateCubeMesh(float size)
	{
		MeshData data;
		const float h = size * 0.5f;

		// 6 faces * 4 vertices = 24 vertices
		// Front face (+Z)
		data.vertices.push_back({ { -h, -h,  h }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  h, -h,  h }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  h,  h,  h }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ { -h,  h,  h }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });

		// Back face (-Z)
		data.vertices.push_back({ {  h, -h, -h }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ { -h, -h, -h }, { 0.0f, 0.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ { -h,  h, -h }, { 0.0f, 0.0f, -1.0f }, { 1.0f, 0.0f }, { -1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  h,  h, -h }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f, 1.0f } });

		// Top face (+Y)
		data.vertices.push_back({ { -h,  h,  h }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  h,  h,  h }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  h,  h, -h }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ { -h,  h, -h }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });

		// Bottom face (-Y)
		data.vertices.push_back({ { -h, -h, -h }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  h, -h, -h }, { 0.0f, -1.0f, 0.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  h, -h,  h }, { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ { -h, -h,  h }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });

		// Right face (+X)
		data.vertices.push_back({ {  h, -h,  h }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f, 1.0f } });
		data.vertices.push_back({ {  h, -h, -h }, { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 0.0f, -1.0f, 1.0f } });
		data.vertices.push_back({ {  h,  h, -h }, { 1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f, 1.0f } });
		data.vertices.push_back({ {  h,  h,  h }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f, 1.0f } });

		// Left face (-X)
		data.vertices.push_back({ { -h, -h, -h }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 1.0f } });
		data.vertices.push_back({ { -h, -h,  h }, { -1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 1.0f } });
		data.vertices.push_back({ { -h,  h,  h }, { -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 1.0f } });
		data.vertices.push_back({ { -h,  h, -h }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 1.0f } });

		data.indices.reserve(36);
		for (uint32_t i = 0; i < 6; ++i)
		{
			const uint32_t base = i * 4;
			data.indices.push_back(base + 0);
			data.indices.push_back(base + 1);
			data.indices.push_back(base + 2);
			data.indices.push_back(base + 0);
			data.indices.push_back(base + 2);
			data.indices.push_back(base + 3);
		}

		ComputeLocalBounds(data);
		return data;
	}

	MeshData CreatePlaneMesh(float width, float depth)
	{
		MeshData data;
		const float hw = width * 0.5f;
		const float hd = depth * 0.5f;

		data.vertices.push_back({ { -hw, 0.0f, -hd }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ { -hw, 0.0f,  hd }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  hw, 0.0f,  hd }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });
		data.vertices.push_back({ {  hw, 0.0f, -hd }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } });

		data.indices = { 0, 1, 2, 0, 2, 3 };

		ComputeLocalBounds(data);
		return data;
	}

	MeshData CreateGrassBladeMesh(uint32_t segments)
	{
		MeshData data;
		segments = std::max(segments, 1u);

		data.vertices.reserve((segments + 1) * 2);
		data.indices.reserve(segments * 12);

		for (uint32_t i = 0; i <= segments; ++i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(segments);
			const float y = t;
			const float w = (1.0f - t * 0.85f) * 0.5f;
			const float z = t * t * 0.15f;

			Math::Vector3 normal(0.0f, -t * 0.2f, 1.0f);
			normal.Normalize();

			VertexMesh vL{};
			vL.position = Math::Vector3(-w, y, z);
			vL.normal = normal;
			vL.texcoord = Math::Vector2(0.0f, t);
			vL.tangent = Math::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
			vL.color = Math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
			data.vertices.push_back(vL);

			VertexMesh vR{};
			vR.position = Math::Vector3(w, y, z);
			vR.normal = normal;
			vR.texcoord = Math::Vector2(1.0f, t);
			vR.tangent = Math::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
			vR.color = Math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
			data.vertices.push_back(vR);
		}

		for (uint32_t i = 0; i < segments; ++i)
		{
			uint32_t i0 = i * 2;
			uint32_t i1 = i * 2 + 1;
			uint32_t i2 = (i + 1) * 2;
			uint32_t i3 = (i + 1) * 2 + 1;

			// Front face
			data.indices.push_back(i0);
			data.indices.push_back(i2);
			data.indices.push_back(i1);

			data.indices.push_back(i1);
			data.indices.push_back(i2);
			data.indices.push_back(i3);

			// Back face
			data.indices.push_back(i0);
			data.indices.push_back(i1);
			data.indices.push_back(i2);

			data.indices.push_back(i1);
			data.indices.push_back(i3);
			data.indices.push_back(i2);
		}

		ComputeLocalBounds(data);

		Submesh submesh{};
		submesh.startIndexLocation = 0;
		submesh.indexCount = static_cast<uint32_t>(data.indices.size());
		submesh.baseVertexLocation = 0;
		submesh.localBounds = data.localBounds;
		submesh.name = "GrassBlade";
		data.submeshes.push_back(submesh);

		return data;
	}

	MeshData CreateSubdividedPlaneMesh(float size, uint32_t resolution)
	{
		MeshData data;
		resolution = std::max(resolution, 1u);
		const float halfSize = size * 0.5f;
		const float step = size / static_cast<float>(resolution);

		data.vertices.reserve((resolution + 1) * (resolution + 1));
		data.indices.reserve(resolution * resolution * 6);

		for (uint32_t iz = 0; iz <= resolution; ++iz)
		{
			const float z = -halfSize + static_cast<float>(iz) * step;
			const float v = static_cast<float>(iz) / static_cast<float>(resolution);

			for (uint32_t ix = 0; ix <= resolution; ++ix)
			{
				const float x = -halfSize + static_cast<float>(ix) * step;
				const float u = static_cast<float>(ix) / static_cast<float>(resolution);

				VertexMesh vert{};
				vert.position = Math::Vector3(x, 0.0f, z);
				vert.normal = Math::Vector3(0.0f, 1.0f, 0.0f);
				vert.texcoord = Math::Vector2(u, v);
				vert.tangent = Math::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
				vert.color = Math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);
				data.vertices.push_back(vert);
			}
		}

		for (uint32_t iz = 0; iz < resolution; ++iz)
		{
			for (uint32_t ix = 0; ix < resolution; ++ix)
			{
				uint32_t i0 = iz * (resolution + 1) + ix;
				uint32_t i1 = (iz + 1) * (resolution + 1) + ix;
				uint32_t i2 = (iz + 1) * (resolution + 1) + (ix + 1);
				uint32_t i3 = iz * (resolution + 1) + (ix + 1);

				data.indices.push_back(i0);
				data.indices.push_back(i1);
				data.indices.push_back(i2);

				data.indices.push_back(i0);
				data.indices.push_back(i2);
				data.indices.push_back(i3);
			}
		}

		ComputeLocalBounds(data);

		Submesh submesh{};
		submesh.startIndexLocation = 0;
		submesh.indexCount = static_cast<uint32_t>(data.indices.size());
		submesh.baseVertexLocation = 0;
		submesh.localBounds = data.localBounds;
		submesh.name = "SubdividedPlane";
		data.submeshes.push_back(submesh);

		return data;
	}

	MeshData CreateSphereMesh(float radius, uint32_t rings, uint32_t slices)
	{
		MeshData data;

		for (uint32_t r = 0; r <= rings; ++r)
		{
			const float phi = static_cast<float>(r) * M_PI_F / static_cast<float>(rings);
			const float sinPhi = std::sin(phi);
			const float cosPhi = std::cos(phi);

			for (uint32_t s = 0; s <= slices; ++s)
			{
				const float theta = static_cast<float>(s) * 2.0f * M_PI_F / static_cast<float>(slices);
				const float sinTheta = std::sin(theta);
				const float cosTheta = std::cos(theta);

				Math::Vector3 norm(sinPhi * cosTheta, cosPhi, sinPhi * sinTheta);
				Math::Vector3 pos = norm * radius;
				Math::Vector2 uv(static_cast<float>(s) / slices, static_cast<float>(r) / rings);
				Math::Vector4 tan(-sinTheta, 0.0f, cosTheta, 1.0f);

				data.vertices.push_back({ pos, norm, uv, tan });
			}
		}

		for (uint32_t r = 0; r < rings; ++r)
		{
			for (uint32_t s = 0; s < slices; ++s)
			{
				const uint32_t i0 = r * (slices + 1) + s;
				const uint32_t i1 = (r + 1) * (slices + 1) + s;
				const uint32_t i2 = (r + 1) * (slices + 1) + (s + 1);
				const uint32_t i3 = r * (slices + 1) + (s + 1);

				data.indices.push_back(i0);
				data.indices.push_back(i2);
				data.indices.push_back(i1);

				data.indices.push_back(i0);
				data.indices.push_back(i3);
				data.indices.push_back(i2);
			}
		}

		ComputeLocalBounds(data);
		return data;
	}


	MeshData LoadMesh(const std::string& filePath)
	{
		std::string lower = ToLower(filePath);
		if (lower.ends_with(".dfmesh"))
		{
			MeshData binaryData;
			if (LoadBinaryMesh(filePath, binaryData))
			{
				return binaryData;
			}
		}

		std::filesystem::path p(filePath);
		std::filesystem::path companionPath = p;
		companionPath.replace_extension(".dfmesh");
		std::string companionStr = companionPath.generic_string();

		if (companionStr != filePath)
		{
			MeshData companionData;
			if (companionStr.starts_with("Templates/"))
			{
				std::string after = companionStr.substr(10);
				auto slashPos = after.find('/');
				if (slashPos != std::string::npos)
				{
					std::string projName = after.substr(0, slashPos);
					std::string projRel = after.substr(slashPos + 1);
					if (LoadBinaryMesh("Build/" + projName + "/Cooked/" + projRel, companionData))
					{
						return companionData;
					}
					if (LoadBinaryMesh("Build/" + projName + "/Cache/Meshes/" + projRel, companionData))
					{
						return companionData;
					}
				}
			}
			if (LoadBinaryMesh("Build/Cooked/" + companionStr, companionData))
			{
				return companionData;
			}
			if (LoadBinaryMesh("Build/Engine/Cache/Meshes/" + companionStr, companionData))
			{
				return companionData;
			}
			if (LoadBinaryMesh("Build/Cache/Meshes/" + companionStr, companionData))
			{
				return companionData;
			}
			if (LoadBinaryMesh("Cooked/" + companionStr, companionData))
			{
				return companionData;
			}
			if (LoadBinaryMesh(companionStr, companionData))
			{
				return companionData;
			}
		}

		MeshData loadedData;
		if (lower.ends_with(".fbx"))
		{
			loadedData = LoadFbxMesh(filePath);
		}
		else
		{
			loadedData = LoadObjMesh(filePath);
			GenerateMeshLODs(loadedData);
		}

		auto resolvedSrc = Core::AssetPathResolver::resolve(filePath);
		if (resolvedSrc.has_value() && !resolvedSrc->isVFS && !resolvedSrc->physicalPath.empty())
		{
			std::filesystem::path outDfMesh;
			if (companionStr.starts_with("Templates/"))
			{
				std::string after = companionStr.substr(10);
				auto slashPos = after.find('/');
				if (slashPos != std::string::npos)
				{
					outDfMesh = std::filesystem::path("Build") / after.substr(0, slashPos) / "Cache" / "Meshes" / after.substr(slashPos + 1);
				}
			}
			if (outDfMesh.empty())
			{
				outDfMesh = std::filesystem::path("Build/Engine/Cache/Meshes") / companionStr;
			}
			SaveBinaryMesh(outDfMesh, loadedData);
		}

		return loadedData;


	}
}
