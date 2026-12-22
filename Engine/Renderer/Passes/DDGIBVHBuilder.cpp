#include "Engine/Renderer/Passes/DDGIBVHBuilder.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace df::renderer::detail
{
	static_assert(sizeof(DDGIBVHNode) == 32, "DDGIBVHNode must remain 32 bytes for StructuredBuffer alignment");
	static_assert(sizeof(DDGITriangle) == 80, "DDGITriangle must remain 80 bytes for StructuredBuffer alignment");

	namespace
	{
		constexpr uint32_t kMaxLeafTriangles = 4u;
		constexpr uint32_t kMaxBVHDepth = 54u;
		constexpr uint32_t kNumSAHBins = 8u;

		struct AABB
		{
			math::Vector3 minPt{1e30f, 1e30f, 1e30f};
			math::Vector3 maxPt{-1e30f, -1e30f, -1e30f};

			void expand(const math::Vector3& p) noexcept
			{
				minPt = math::Vector3::Min(minPt, p);
				maxPt = math::Vector3::Max(maxPt, p);
			}
			void expand(const AABB& o) noexcept
			{
				minPt = math::Vector3::Min(minPt, o.minPt);
				maxPt = math::Vector3::Max(maxPt, o.maxPt);
			}

			[[nodiscard]] float surfaceArea() const noexcept
			{
				const math::Vector3 e = math::Vector3::Max(maxPt - minPt, math::Vector3(0.0f, 0.0f, 0.0f));
				return 2.0f * (e.x * e.y + e.y * e.z + e.z * e.x);
			}
		};

		inline float component(const math::Vector3& v, int axis) noexcept
		{
			return (axis == 0) ? v.x : ((axis == 1) ? v.y : v.z);
		}
		inline math::Vector3 triCentroid(const DDGITriangle& t) noexcept
		{
			return (t.v0 + t.v1 + t.v2) * (1.0f / 3.0f);
		}

		void appendSubmeshTriangles(const MeshData& meshData, const Submesh& sub, const DDGISubmeshMaterial& mat,
			std::vector<DDGITriangle>& outTris)
		{
			const uint32_t totalIndices = static_cast<uint32_t>(meshData.indices.size());
			const uint32_t totalVerts = static_cast<uint32_t>(meshData.vertices.size());
			if (sub.indexCount < 3u || sub.startIndexLocation >= totalIndices) return;

			const uint32_t availIndices = std::min(sub.indexCount, totalIndices - sub.startIndexLocation);
			const uint32_t triCount = availIndices / 3u;
			const bool decimateSubmesh = triCount > 1024u;

			std::unordered_map<uint64_t, uint32_t> cellToVert;
			std::unordered_set<uint64_t> seenTris;
			const math::Vector3 bMin(sub.localBounds.Center.x - sub.localBounds.Extents.x,
				sub.localBounds.Center.y - sub.localBounds.Extents.y,
				sub.localBounds.Center.z - sub.localBounds.Extents.z);

			auto mapVertex = [&](uint32_t idx) -> uint32_t
			{
				if (!decimateSubmesh) return idx;
				const auto& v = meshData.vertices[idx];
				constexpr float kCellSize = 0.24f;
				const uint64_t gx =
					static_cast<uint64_t>(std::max(0, static_cast<int>((v.position.x - bMin.x) / kCellSize))) &
					0x1FFFFFu;
				const uint64_t gy =
					static_cast<uint64_t>(std::max(0, static_cast<int>((v.position.y - bMin.y) / kCellSize))) &
					0x1FFFFFu;
				const uint64_t gz =
					static_cast<uint64_t>(std::max(0, static_cast<int>((v.position.z - bMin.z) / kCellSize))) &
					0x1FFFFFu;
				const uint64_t key = gx | (gy << 21) | (gz << 42);
				auto [it, inserted] = cellToVert.emplace(key, idx);
				return it->second;
			};

			const uint32_t flags = (mat.twoSided ? 1u : 0u) | ((mat.isCloth || sub.isCloth) ? 2u : 0u);
			for (uint32_t t = 0; t < triCount; ++t)
			{
				const int64_t bv = static_cast<int64_t>(sub.baseVertexLocation);
				const int64_t i0 = bv + static_cast<int64_t>(meshData.indices[sub.startIndexLocation + t * 3u + 0u]);
				const int64_t i1 = bv + static_cast<int64_t>(meshData.indices[sub.startIndexLocation + t * 3u + 1u]);
				const int64_t i2 = bv + static_cast<int64_t>(meshData.indices[sub.startIndexLocation + t * 3u + 2u]);
				if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= totalVerts || i1 >= totalVerts || i2 >= totalVerts) continue;

				const uint32_t raw0 = static_cast<uint32_t>(i0);
				const uint32_t raw1 = static_cast<uint32_t>(i1);
				const uint32_t raw2 = static_cast<uint32_t>(i2);
				uint32_t vIdx0 = mapVertex(raw0), vIdx1 = mapVertex(raw1), vIdx2 = mapVertex(raw2);
				if (decimateSubmesh && (vIdx0 == vIdx1 || vIdx1 == vIdx2 || vIdx0 == vIdx2)) continue;

				if (decimateSubmesh)
				{
					// Deduplicate collapsed triangles and preserve original geometric winding
					uint32_t s[3] = {vIdx0, vIdx1, vIdx2};
					if (s[0] > s[1]) std::swap(s[0], s[1]);
					if (s[1] > s[2]) std::swap(s[1], s[2]);
					if (s[0] > s[1]) std::swap(s[0], s[1]);
					const uint64_t triKey = (static_cast<uint64_t>(s[0]) * 73856093ULL) ^
											(static_cast<uint64_t>(s[1]) * 19349663ULL) ^
											(static_cast<uint64_t>(s[2]) * 83492791ULL);
					if (!seenTris.insert(triKey).second) continue;

					const math::Vector3 origN =
						(meshData.vertices[raw1].position - meshData.vertices[raw0].position)
							.Cross(meshData.vertices[raw2].position - meshData.vertices[raw0].position);
					const math::Vector3 newN =
						(meshData.vertices[vIdx1].position - meshData.vertices[vIdx0].position)
							.Cross(meshData.vertices[vIdx2].position - meshData.vertices[vIdx0].position);
					if (newN.Dot(origN) < 0.0f) std::swap(vIdx1, vIdx2);
				}

				const math::Vector3& p0 = meshData.vertices[vIdx0].position;
				const math::Vector3& p1 = meshData.vertices[vIdx1].position;
				const math::Vector3& p2 = meshData.vertices[vIdx2].position;
				const math::Vector3 crossN = (p1 - p0).Cross(p2 - p0);
				if (crossN.LengthSquared() <= 1e-10f) continue;

				DDGITriangle tri{};
				tri.v0 = p0;
				tri.v1 = p1;
				tri.v2 = p2;
				tri.flags = flags;
				tri.metallic = mat.metallic;
				tri.albedo = mat.albedo;
				tri.emissive = mat.emissive;
				outTris.push_back(tri);
			}
		}

		void subdivideBVHNode(uint32_t nodeIdx, uint32_t firstTri, uint32_t count, uint32_t depth,
			std::vector<DDGITriangle>& tris, std::vector<DDGIBVHNode>& nodes)
		{
			AABB geomBounds{};
			AABB centroidBounds{};
			for (uint32_t i = firstTri; i < firstTri + count; ++i)
			{
				const DDGITriangle& t = tris[i];
				geomBounds.expand(t.v0);
				geomBounds.expand(t.v1);
				geomBounds.expand(t.v2);
				centroidBounds.expand(triCentroid(t));
			}

			nodes[nodeIdx].bboxMin = geomBounds.minPt;
			nodes[nodeIdx].bboxMax = geomBounds.maxPt;

			if (count <= kMaxLeafTriangles || depth >= kMaxBVHDepth)
			{
				nodes[nodeIdx].leftFirst = firstTri;
				nodes[nodeIdx].triCount = count;
				return;
			}

			const math::Vector3 cExtent = centroidBounds.maxPt - centroidBounds.minPt;
			int bestAxis = -1;
			float bestSplit = 0.0f;
			float bestCost = static_cast<float>(count) * geomBounds.surfaceArea();
			const float parentArea = std::max(geomBounds.surfaceArea(), 1e-8f);

			for (int axis = 0; axis < 3; ++axis)
			{
				const float axisLen = component(cExtent, axis);
				if (axisLen <= 1e-5f) continue;

				AABB binBounds[kNumSAHBins]{};
				uint32_t binCounts[kNumSAHBins]{};
				const float scale = static_cast<float>(kNumSAHBins) / axisLen;
				const float minAxis = component(centroidBounds.minPt, axis);

				for (uint32_t i = firstTri; i < firstTri + count; ++i)
				{
					const float cVal = component(triCentroid(tris[i]), axis);
					uint32_t bin = static_cast<uint32_t>((cVal - minAxis) * scale);
					if (bin >= kNumSAHBins) bin = kNumSAHBins - 1u;
					binCounts[bin]++;
					binBounds[bin].expand(tris[i].v0);
					binBounds[bin].expand(tris[i].v1);
					binBounds[bin].expand(tris[i].v2);
				}

				AABB leftBox[kNumSAHBins - 1u]{};
				uint32_t leftCnt[kNumSAHBins - 1u]{};
				AABB rightBox[kNumSAHBins - 1u]{};
				uint32_t rightCnt[kNumSAHBins - 1u]{};

				AABB curLeft{};
				uint32_t curLeftCnt = 0u;
				AABB curRight{};
				uint32_t curRightCnt = 0u;

				for (uint32_t b = 0; b < kNumSAHBins - 1u; ++b)
				{
					curLeftCnt += binCounts[b];
					leftCnt[b] = curLeftCnt;
					if (binCounts[b] > 0u) curLeft.expand(binBounds[b]);
					leftBox[b] = curLeft;

					const uint32_t rb = (kNumSAHBins - 1u) - b;
					curRightCnt += binCounts[rb];
					rightCnt[rb - 1u] = curRightCnt;
					if (binCounts[rb] > 0u) curRight.expand(binBounds[rb]);
					rightBox[rb - 1u] = curRight;
				}

				for (uint32_t b = 0; b < kNumSAHBins - 1u; ++b)
				{
					if (leftCnt[b] == 0u || rightCnt[b] == 0u) continue;
					const float totalCost = 0.125f * parentArea + leftCnt[b] * leftBox[b].surfaceArea() +
											rightCnt[b] * rightBox[b].surfaceArea();
					if (totalCost < bestCost)
					{
						bestCost = totalCost;
						bestAxis = axis;
						bestSplit = minAxis + (static_cast<float>(b + 1u) / static_cast<float>(kNumSAHBins)) * axisLen;
					}
				}
			}

			if (bestAxis < 0)
			{
				nodes[nodeIdx].leftFirst = firstTri;
				nodes[nodeIdx].triCount = count;
				return;
			}

			auto firstIt = tris.begin() + static_cast<std::ptrdiff_t>(firstTri);
			auto lastIt = firstIt + static_cast<std::ptrdiff_t>(count);
			auto midIt = std::partition(firstIt, lastIt, [bestAxis, bestSplit](const DDGITriangle& t)
				{ return component(triCentroid(t), bestAxis) < bestSplit; });

			uint32_t leftCount = static_cast<uint32_t>(std::distance(firstIt, midIt));
			if (leftCount == 0u || leftCount == count)
			{
				leftCount = count / 2u;
				midIt = firstIt + static_cast<std::ptrdiff_t>(leftCount);
				std::nth_element(firstIt, midIt, lastIt, [bestAxis](const DDGITriangle& a, const DDGITriangle& b)
					{ return component(triCentroid(a), bestAxis) < component(triCentroid(b), bestAxis); });
			}

			const uint32_t leftChildIdx = static_cast<uint32_t>(nodes.size());
			nodes[nodeIdx].leftFirst = leftChildIdx;
			nodes[nodeIdx].triCount = 0u;
			nodes.emplace_back();
			nodes.emplace_back();

			subdivideBVHNode(leftChildIdx, firstTri, leftCount, depth + 1u, tris, nodes);
			subdivideBVHNode(leftChildIdx + 1u, firstTri + leftCount, count - leftCount, depth + 1u, tris, nodes);
		}

		bool isApproxIdentityMatrix(const math::Matrix& m) noexcept
		{
			const float* a = reinterpret_cast<const float*>(&m);
			const float* b = reinterpret_cast<const float*>(&math::Matrix::Identity);
			float diff = 0.0f;
			for (int i = 0; i < 16; ++i) diff += std::abs(a[i] - b[i]);
			return diff < 1e-5f;
		}

		float determinant3x3(const math::Matrix& m) noexcept
		{
			return m._11 * (m._22 * m._33 - m._23 * m._32) - m._12 * (m._21 * m._33 - m._23 * m._31) +
				   m._13 * (m._21 * m._32 - m._22 * m._31);
		}

		void hashBytes(uint64_t& h, const void* ptr, size_t len) noexcept
		{
			const auto* bytes = static_cast<const uint8_t*>(ptr);
			for (size_t i = 0; i < len; ++i)
			{
				h ^= static_cast<uint64_t>(bytes[i]);
				h *= 1099511628211ULL;
			}
		}

		bool intersectAABB(const math::Vector3& orig, const math::Vector3& invDir, const math::Vector3& bMin,
			const math::Vector3& bMax, float tMax) noexcept
		{
			const float tx0 = (bMin.x - orig.x) * invDir.x, tx1 = (bMax.x - orig.x) * invDir.x;
			const float ty0 = (bMin.y - orig.y) * invDir.y, ty1 = (bMax.y - orig.y) * invDir.y;
			const float tz0 = (bMin.z - orig.z) * invDir.z, tz1 = (bMax.z - orig.z) * invDir.z;
			const float tEnter = std::max({std::min(tx0, tx1), std::min(ty0, ty1), std::min(tz0, tz1)});
			const float tExit = std::min({std::max(tx0, tx1), std::max(ty0, ty1), std::max(tz0, tz1)});
			return (tExit >= 0.0f) && (tEnter <= tExit) && (tEnter < tMax);
		}
	}

	void extractDDGITriangles(const MeshData& meshData, const std::vector<DDGISubmeshMaterial>& submeshMats,
		std::vector<DDGITriangle>& outTris)
	{
		outTris.clear();
		if (meshData.vertices.empty() || meshData.indices.empty()) return;

		const std::vector<Submesh>& srcSubmeshes =
			!meshData.submeshes.empty()
				? meshData.submeshes
				: ((!meshData.lodLevels.empty() && !meshData.lodLevels.front().submeshes.empty())
						  ? meshData.lodLevels.front().submeshes
						  : meshData.submeshes);

		if (srcSubmeshes.empty())
		{
			Submesh single{};
			single.startIndexLocation = 0u;
			single.indexCount = static_cast<uint32_t>(meshData.indices.size());
			single.localBounds = meshData.localBounds;
			const DDGISubmeshMaterial mat = !submeshMats.empty() ? submeshMats[0] : DDGISubmeshMaterial{};
			appendSubmeshTriangles(meshData, single, mat, outTris);
			return;
		}

		for (size_t s = 0; s < srcSubmeshes.size(); ++s)
		{
			const DDGISubmeshMaterial mat = (s < submeshMats.size()) ? submeshMats[s] : DDGISubmeshMaterial{};
			appendSubmeshTriangles(meshData, srcSubmeshes[s], mat, outTris);
		}
	}

	void buildDDGIBVH(std::vector<DDGITriangle>& tris, std::vector<DDGIBVHNode>& outNodes)
	{
		outNodes.clear();
		if (tris.empty()) return;

		outNodes.reserve(tris.size() * 2u);
		outNodes.emplace_back();
		subdivideBVHNode(0u, 0u, static_cast<uint32_t>(tris.size()), 0u, tris, outNodes);
	}

	uint64_t computeDDGIBVHSceneHash(const std::vector<DDGIBVHSourceMesh>& sources) noexcept
	{
		uint64_t h = 14695981039346656037ULL;
		for (const auto& src : sources)
		{
			hashBytes(h, src.meshPath.data(), src.meshPath.size());
			hashBytes(h, &src.world, sizeof(math::Matrix));
			const uint32_t triCount = src.gpu ? static_cast<uint32_t>(src.gpu->ddgiTriangles.size()) : 0u;
			hashBytes(h, &triCount, sizeof(triCount));
			hashBytes(h, &src.hasMaterialOverride, sizeof(src.hasMaterialOverride));
			hashBytes(h, &src.materialIdentity, sizeof(src.materialIdentity));
		}
		return h;
	}

	uint64_t computeDDGIBVHTopologyHash(const std::vector<DDGIBVHSourceMesh>& sources) noexcept
	{
		uint64_t h = 14695981039346656037ULL;
		for (const auto& src : sources)
		{
			hashBytes(h, src.meshPath.data(), src.meshPath.size());
			const uint32_t triCount = src.gpu ? static_cast<uint32_t>(src.gpu->ddgiTriangles.size()) : 0u;
			hashBytes(h, &triCount, sizeof(triCount));
			hashBytes(h, &src.hasMaterialOverride, sizeof(src.hasMaterialOverride));
			hashBytes(h, &src.materialIdentity, sizeof(src.materialIdentity));
		}
		return h;
	}

	void assembleWorldDDGIBVH(const std::vector<DDGIBVHSourceMesh>& sources, std::vector<DDGITriangle>& outTris,
		std::vector<DDGIBVHNode>& outNodes)
	{
		outTris.clear();
		outNodes.clear();
		if (sources.empty()) return;

		if (sources.size() == 1 && !sources[0].hasMaterialOverride && sources[0].gpu &&
			isApproxIdentityMatrix(sources[0].world))
		{
			outTris = sources[0].gpu->ddgiTriangles;
			outNodes = sources[0].gpu->ddgiBvhNodes;
			return;
		}

		for (const auto& src : sources)
		{
			if (!src.gpu) continue;
			const math::Matrix& w = src.world;
			const bool flipWinding = determinant3x3(w) < 0.0f;
			const uint32_t ovFlags =
				(src.overrideMaterial.twoSided ? 1u : 0u) | (src.overrideMaterial.isCloth ? 2u : 0u);

			for (const DDGITriangle& localTri : src.gpu->ddgiTriangles)
			{
				DDGITriangle worldTri = localTri;
				worldTri.v0 = math::Vector3::Transform(localTri.v0, w);
				worldTri.v1 = math::Vector3::Transform(flipWinding ? localTri.v2 : localTri.v1, w);
				worldTri.v2 = math::Vector3::Transform(flipWinding ? localTri.v1 : localTri.v2, w);
				if (src.hasMaterialOverride)
				{
					worldTri.albedo = src.overrideMaterial.albedo;
					worldTri.emissive = src.overrideMaterial.emissive;
					worldTri.metallic = src.overrideMaterial.metallic;
					worldTri.flags = ovFlags;
				}
				outTris.push_back(worldTri);
			}
		}

		buildDDGIBVH(outTris, outNodes);
	}

	bool traceDDGIBVHRay(const std::vector<DDGIBVHNode>& nodes, const std::vector<DDGITriangle>& tris,
		const math::Vector3& origin, const math::Vector3& dir, float maxDist, float& outT, math::Vector3& outNormal,
		bool& outIsBackface)
	{
		outT = maxDist;
		outNormal = math::Vector3(0.0f, 1.0f, 0.0f);
		outIsBackface = false;
		if (nodes.empty() || tris.empty())
		{
			return false;
		}

		const math::Vector3 invDir(std::abs(dir.x) > 1e-7f ? (1.0f / dir.x) : 1e8f,
			std::abs(dir.y) > 1e-7f ? (1.0f / dir.y) : 1e8f, std::abs(dir.z) > 1e-7f ? (1.0f / dir.z) : 1e8f);

		uint32_t stack[64]{};
		int sp = 0;
		stack[sp++] = 0u;
		bool hitAny = false;

		while (sp > 0)
		{
			const DDGIBVHNode& node = nodes[stack[--sp]];
			if (!intersectAABB(origin, invDir, node.bboxMin, node.bboxMax, outT))
			{
				continue;
			}

			if (node.triCount > 0u)
			{
				for (uint32_t k = 0u; k < node.triCount; ++k)
				{
					const DDGITriangle& tri = tris[node.leftFirst + k];
					const math::Vector3 e1 = tri.v1 - tri.v0;
					const math::Vector3 e2 = tri.v2 - tri.v0;
					const math::Vector3 pvec = dir.Cross(e2);
					const float det = e1.Dot(pvec);
					if (std::abs(det) < 1e-7f) continue;

					const float invDet = 1.0f / det;
					const math::Vector3 tvec = origin - tri.v0;
					const float u = tvec.Dot(pvec) * invDet;
					if (u < -1e-4f || u > 1.0001f) continue;

					const math::Vector3 qvec = tvec.Cross(e1);
					const float v = dir.Dot(qvec) * invDet;
					if (v < -1e-4f || (u + v) > 1.0002f) continue;

					const float t = e2.Dot(qvec) * invDet;
					if (t > 0.002f && t < outT)
					{
						math::Vector3 n = e1.Cross(e2);
						if (n.LengthSquared() > 1e-10f) n.Normalize();
						else n = math::Vector3(0.0f, 1.0f, 0.0f);

						const bool twoSided = (tri.flags & 1u) != 0u;
						const bool backFacing = dir.Dot(n) > 0.0f;
						outT = t;
						outIsBackface = (!twoSided) && backFacing;
						outNormal = backFacing ? -n : n;
						hitAny = true;
					}
				}
			}
			else if (sp < 62)
			{
				stack[sp++] = node.leftFirst + 1u;
				stack[sp++] = node.leftFirst;
			}
		}

		return hitAny;
	}
}
