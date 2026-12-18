#include "TerrainGenerator.h"
#include "Engine/Core/Scene/TerrainHeightfield.h"
#include <algorithm>
#include <cmath>

namespace df::renderer
{
	MeshData TerrainGenerator::generateTerrainMesh(const TerrainComponent& tc)
	{
		MeshData mesh;
		uint32_t res = std::max(tc.resolution, 2u);
		float size = tc.worldSize;
		float halfSize = size * 0.5f;
		float step = size / static_cast<float>(res);

		mesh.vertices.reserve((res + 1) * (res + 1));
		mesh.indices.reserve(res * res * 6);

		for (uint32_t iz = 0; iz <= res; ++iz)
		{
			float localZ = -halfSize + static_cast<float>(iz) * step;
			float v = static_cast<float>(iz) / static_cast<float>(res);

			for (uint32_t ix = 0; ix <= res; ++ix)
			{
				float localX = -halfSize + static_cast<float>(ix) * step;
				float u = static_cast<float>(ix) / static_cast<float>(res);

				float y = TerrainHeightfield::sampleHeight(tc, localX, localZ);
				math::Vector3 normal = TerrainHeightfield::sampleNormal(tc, localX, localZ);

				VertexMesh vert{};
				vert.position = math::Vector3(localX, y, localZ);
				vert.normal = normal;
				vert.texcoord = math::Vector2(u, v);
				vert.tangent = math::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
				vert.color = math::Vector4(1.0f, 1.0f, 1.0f, 1.0f);

				mesh.vertices.push_back(vert);
			}
		}

		for (uint32_t iz = 0; iz < res; ++iz)
		{
			for (uint32_t ix = 0; ix < res; ++ix)
			{
				uint32_t i0 = iz * (res + 1) + ix;
				uint32_t i1 = (iz + 1) * (res + 1) + ix;
				uint32_t i2 = (iz + 1) * (res + 1) + (ix + 1);
				uint32_t i3 = iz * (res + 1) + (ix + 1);

				// Quad triangulated as 2 triangles
				mesh.indices.push_back(i0);
				mesh.indices.push_back(i1);
				mesh.indices.push_back(i2);

				mesh.indices.push_back(i0);
				mesh.indices.push_back(i2);
				mesh.indices.push_back(i3);
			}
		}

		Submesh submesh{};
		submesh.startIndexLocation = 0;
		submesh.indexCount = static_cast<uint32_t>(mesh.indices.size());
		submesh.baseVertexLocation = 0;
		submesh.name = "Terrain";
		mesh.submeshes.push_back(submesh);

		return mesh;
	}
}
