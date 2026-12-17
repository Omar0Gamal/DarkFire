#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/RHI/IRHI.h"
#include "Engine/Renderer/MeshPrimitives.h"
#include "Engine/Shaders/Shared/Bindings.h"
#include <cstdint>
#include <memory>
#include <vector>

namespace df::renderer
{
	// Shorthands for the shared GPU resource handles the renderer holds.
	using TexturePtr = std::shared_ptr<rhi::IGpuTexture>;
	using BufferPtr = std::shared_ptr<rhi::IGpuBuffer>;

	struct GpuInstanceData
	{
		math::Matrix world;
		math::Matrix prevWorld;
		math::Vector3 aabbMin;
		float pad0 = 0.0f;
		math::Vector3 aabbMax;
		uint32_t entityId = 0;
		uint32_t materialId = 0;
		uint32_t batchId = 0;
		uint32_t startIndex = 0;
		uint32_t indexCount = 0;
	};

	struct DrawIndexedInstancedIndirectArgs
	{
		uint32_t indexCountPerInstance = 0;
		uint32_t instanceCount = 0;
		uint32_t startIndexLocation = 0;
		int32_t baseVertexLocation = 0;
		uint32_t startInstanceLocation = 0;
	};

	struct ClusterAABB
	{
		math::Vector4 minPoint;
		math::Vector4 maxPoint;
	};

	struct CBClusterBuild
	{
		math::Matrix invProjection;
		math::Vector2 tileDimensions;
		math::Vector2 viewportSize;
		float nearZ = 0.1f;
		float farZ = 250.0f;
		math::Vector2 pad0{0.0f, 0.0f};
	};

	struct CBClusterAssign
	{
		math::Matrix viewMatrix;
		uint32_t lightCount = 0;
		uint32_t maxIndices = 0;
		math::Vector2 pad0{0.0f, 0.0f};
	};

	struct CBCullData
	{
		math::Vector4 frustumPlanes[6];
		math::Vector4 cascadePlanes[24];
		uint32_t instanceCount = 0;
		uint32_t cascadeCount = 0;
		uint32_t batchCount = 0;
		uint32_t pad0 = 0;
	};

	struct CBTAA
	{
		math::Vector4 jitterAndBlend; // xy = jitter UV, z = blend factor (0.92), w = sharpness (0.25)
		math::Vector4 resolution;     // xy = resolution, zw = 1.0 / resolution
	};

	struct GpuMesh
	{
		std::shared_ptr<rhi::IGpuBuffer> vertexBuffer;
		std::shared_ptr<rhi::IGpuBuffer> indexBuffer;
		uint32_t indexCount = 0;
		std::vector<Submesh> submeshes;
		std::vector<MeshLodLevel> lodLevels;
		math::BoundingBox localBounds{};
		uint32_t shadowOpaqueStartIndex = 0;
		uint32_t shadowOpaqueIndexCount = 0;
		std::vector<DDGITriangle> ddgiTriangles;
		std::vector<DDGIBVHNode> ddgiBvhNodes;
	};
}
