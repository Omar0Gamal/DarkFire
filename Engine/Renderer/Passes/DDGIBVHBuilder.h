#pragma once

#include "Engine/Core/Defines.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Renderer/MeshPrimitives.h"
#include "Engine/Renderer/SceneRendererTypes.h"
#include "Engine/Shaders/Shared/Bindings.h"
#include <cstdint>
#include <vector>

namespace df::renderer::detail
{
	struct DDGISubmeshMaterial
	{
		math::Vector3 albedo{0.8f, 0.8f, 0.8f};
		math::Vector3 emissive{0.0f, 0.0f, 0.0f};
		float metallic = 0.0f;
		bool twoSided = false;
		bool isCloth = false;
	};

	struct DDGIBVHSourceMesh
	{
		std::string meshPath;
		math::Matrix world = math::Matrix::Identity;
		const GpuMesh* gpu = nullptr;
		bool hasMaterialOverride = false;
		DDGISubmeshMaterial overrideMaterial{};
		const void* materialIdentity = nullptr;
	};

	/// Extracts simplified local-space ray-tracing triangles from the lowest-detail mesh LOD.
	DF_API void extractDDGITriangles(const MeshData& meshData, const std::vector<DDGISubmeshMaterial>& submeshMats,
		std::vector<DDGITriangle>& outTris);

	/// Builds a binary AABB SAH BVH over `tris`, permuting `tris` in-place to match leaf spans.
	DF_API void buildDDGIBVH(std::vector<DDGITriangle>& tris, std::vector<DDGIBVHNode>& outNodes);

	/// Computes a deterministic hash for scene BVH sources to detect transform/material/topology updates.
	[[nodiscard]] DF_API uint64_t computeDDGIBVHSceneHash(const std::vector<DDGIBVHSourceMesh>& sources) noexcept;
	/// Like computeDDGIBVHSceneHash but without the world matrices: changes only when meshes, triangle counts or
	/// materials change, not when something merely moves.
	[[nodiscard]] DF_API uint64_t computeDDGIBVHTopologyHash(const std::vector<DDGIBVHSourceMesh>& sources) noexcept;

	/// Builds or copies the world-space BVH across all imported BVH sources.
	void assembleWorldDDGIBVH(const std::vector<DDGIBVHSourceMesh>& sources, std::vector<DDGITriangle>& outTris,
		std::vector<DDGIBVHNode>& outNodes);

	/// Traces a single world/local-space ray against a built DDGI triangle BVH (used by probe relocation).
	DF_API bool traceDDGIBVHRay(const std::vector<DDGIBVHNode>& nodes, const std::vector<DDGITriangle>& tris,
		const math::Vector3& origin, const math::Vector3& dir, float maxDist, float& outT, math::Vector3& outNormal,
		bool& outIsBackface);
}
