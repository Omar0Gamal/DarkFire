#include "CookMeshes.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <cmath>
#include <set>
#include <queue>
#include <map>
#include <unordered_map>
#include <algorithm>
#include <cstring>

namespace dfcook
{
	struct SymMatrix4
	{
		double m[10]{}; // Symmetric 4x4 matrix stored as 10 doubles:
		                // 00, 01, 02, 03, 11, 12, 13, 22, 23, 33

		SymMatrix4() = default;
		SymMatrix4(double a, double b, double c, double d) {
			m[0] = a * a; m[1] = a * b; m[2] = a * c; m[3] = a * d;
			m[4] = b * b; m[5] = b * c; m[6] = b * d;
			m[7] = c * c; m[8] = c * d; m[9] = d * d;
		}
		SymMatrix4& operator+=(const SymMatrix4& o) { for (int i = 0; i < 10; ++i) m[i] += o.m[i]; return *this; }
		SymMatrix4& operator*=(double s) { for (int i = 0; i < 10; ++i) m[i] *= s; return *this; }

		double evaluate(double x, double y, double z) const
		{
			return m[0] * x * x + 2.0 * m[1] * x * y + 2.0 * m[2] * x * z + 2.0 * m[3] * x
			     + m[4] * y * y + 2.0 * m[5] * y * z + 2.0 * m[6] * y
			     + m[7] * z * z + 2.0 * m[8] * z
			     + m[9];
		}
	};

	void OptimizeVertexCache(std::vector<uint32_t>& indices, size_t vertexCount)
	{
		size_t triCount = indices.size() / 3;
		if (triCount <= 1 || vertexCount == 0) return;

		std::vector<std::vector<uint32_t>> vertexTriangles(vertexCount);
		for (uint32_t i = 0; i < triCount; ++i)
		{
			for (int j = 0; j < 3; ++j)
			{
				uint32_t v = indices[i * 3 + j];
				if (v < vertexCount)
				{
					vertexTriangles[v].push_back(i);
				}
			}
		}

		std::vector<int32_t> valences(vertexCount);
		for (size_t v = 0; v < vertexCount; ++v)
		{
			valences[v] = static_cast<int32_t>(vertexTriangles[v].size());
		}

		std::vector<bool> triEmitted(triCount, false);
		std::vector<uint32_t> optimizedIndices;
		optimizedIndices.reserve(indices.size());

		constexpr size_t kMaxCacheSize = 32;
		std::vector<uint32_t> cache;
		cache.reserve(kMaxCacheSize + 3);

		size_t cursor = 0;

		auto emitTriangle = [&](uint32_t t)
		{
			triEmitted[t] = true;
			for (int j = 0; j < 3; ++j)
			{
				uint32_t v = indices[t * 3 + j];
				optimizedIndices.push_back(v);
				if (v < vertexCount)
				{
					valences[v]--;
					auto it = std::find(cache.begin(), cache.end(), v);
					if (it != cache.end())
					{
						cache.erase(it);
					}
					cache.insert(cache.begin(), v);
					if (cache.size() > kMaxCacheSize)
					{
						cache.pop_back();
					}
				}
			}
		};

		while (optimizedIndices.size() < indices.size())
		{
			int bestTri = -1;
			int bestScore = -1;

			for (uint32_t v : cache)
			{
				if (valences[v] <= 0) continue;

				for (uint32_t t : vertexTriangles[v])
				{
					if (triEmitted[t]) continue;

					int score = 0;
					for (int j = 0; j < 3; ++j)
					{
						uint32_t tv = indices[t * 3 + j];
						if (tv < vertexCount)
						{
							score += (valences[tv] == 1) ? 100 : (10 - std::min(valences[tv], 10));
						}
					}

					if (score > bestScore)
					{
						bestScore = score;
						bestTri = static_cast<int>(t);
					}
				}

				if (bestTri != -1) break;
			}

			if (bestTri == -1)
			{
				while (cursor < triCount && triEmitted[cursor])
				{
					cursor++;
				}
				if (cursor < triCount)
				{
					bestTri = static_cast<int>(cursor);
				}
			}

			if (bestTri != -1)
			{
				emitTriangle(static_cast<uint32_t>(bestTri));
			}
			else
			{
				break;
			}
		}

		indices = std::move(optimizedIndices);
	}

	bool SimplifyMeshQEM(
		const std::vector<float>& positions,
		const std::vector<uint32_t>& inputIndices,
		float targetRatio,
		std::vector<uint32_t>& outputIndices
	)
	{
		size_t vertexCount = positions.size() / 3;
		size_t triCount = inputIndices.size() / 3;
		if (vertexCount < 4 || triCount < 4)
		{
			outputIndices = inputIndices;
			OptimizeVertexCache(outputIndices, vertexCount);
			return true;
		}

		size_t targetTriCount = static_cast<size_t>(triCount * std::clamp(targetRatio, 0.05f, 1.0f));
		if (targetTriCount >= triCount)
		{
			outputIndices = inputIndices;
			OptimizeVertexCache(outputIndices, vertexCount);
			return true;
		}

		struct Vertex
		{
			double p[3];
			SymMatrix4 q;
			int parent = -1;
		};

		std::vector<Vertex> vertices(vertexCount);
		for (size_t i = 0; i < vertexCount; ++i) {
			vertices[i].p[0] = positions[i * 3 + 0]; vertices[i].p[1] = positions[i * 3 + 1]; vertices[i].p[2] = positions[i * 3 + 2];
			vertices[i].parent = static_cast<int>(i);
		}

		auto findRoot = [&](auto& self, int i) -> int {
			if (vertices[i].parent == i) return i;
			return vertices[i].parent = self(self, vertices[i].parent);
		};

		struct Triangle
		{
			int v[3];
			double n[3];
			bool deleted = false;
		};

		std::vector<Triangle> triangles(triCount);

		struct EdgeFaceRef
		{
			int triIdx;
			int u;
			int v;
		};
		std::map<std::pair<int, int>, std::vector<EdgeFaceRef>> edgeTriMap;

		for (size_t i = 0; i < triCount; ++i)
		{
			int v0 = static_cast<int>(inputIndices[i * 3 + 0]);
			int v1 = static_cast<int>(inputIndices[i * 3 + 1]);
			int v2 = static_cast<int>(inputIndices[i * 3 + 2]);
			triangles[i].v[0] = v0; triangles[i].v[1] = v1; triangles[i].v[2] = v2;
			triangles[i].n[0] = 0; triangles[i].n[1] = 0; triangles[i].n[2] = 0;

			double p0[3] = { vertices[v0].p[0], vertices[v0].p[1], vertices[v0].p[2] };
			double p1[3] = { vertices[v1].p[0], vertices[v1].p[1], vertices[v1].p[2] };
			double p2[3] = { vertices[v2].p[0], vertices[v2].p[1], vertices[v2].p[2] };
			double e1[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
			double e2[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
			double n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };

			double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			if (len > 1e-12)
			{
				n[0] /= len; n[1] /= len; n[2] /= len;
				triangles[i].n[0] = n[0];
				triangles[i].n[1] = n[1];
				triangles[i].n[2] = n[2];

				double d = -(n[0] * p0[0] + n[1] * p0[1] + n[2] * p0[2]);
				SymMatrix4 K(n[0], n[1], n[2], d);
				vertices[v0].q += K;
				vertices[v1].q += K;
				vertices[v2].q += K;
			}

			for (int j = 0; j < 3; ++j)
			{
				int eu = triangles[i].v[j];
				int ev = triangles[i].v[(j + 1) % 3];
				int k0 = std::min(eu, ev);
				int k1 = std::max(eu, ev);
				edgeTriMap[{ k0, k1 }].push_back({ static_cast<int>(i), eu, ev });
			}
		}

		for (const auto& [edgeKey, refs] : edgeTriMap)
		{
			if (refs.size() == 1)
			{
				const auto& ref = refs[0];
				int u = ref.u;
				int v = ref.v;
				const auto& tri = triangles[ref.triIdx];

				double p0[3] = { vertices[u].p[0], vertices[u].p[1], vertices[u].p[2] };
				double p1[3] = { vertices[v].p[0], vertices[v].p[1], vertices[v].p[2] };

				double eDir[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
				double elen = std::sqrt(eDir[0] * eDir[0] + eDir[1] * eDir[1] + eDir[2] * eDir[2]);
				if (elen > 1e-12)
				{
					eDir[0] /= elen; eDir[1] /= elen; eDir[2] /= elen;
					double bNorm[3] = { tri.n[1] * eDir[2] - tri.n[2] * eDir[1], tri.n[2] * eDir[0] - tri.n[0] * eDir[2], tri.n[0] * eDir[1] - tri.n[1] * eDir[0] };
					double bLen = std::sqrt(bNorm[0] * bNorm[0] + bNorm[1] * bNorm[1] + bNorm[2] * bNorm[2]);
					if (bLen > 1e-12)
					{
						bNorm[0] /= bLen; bNorm[1] /= bLen; bNorm[2] /= bLen;
						double bd = -(bNorm[0] * p0[0] + bNorm[1] * p0[1] + bNorm[2] * p0[2]);
						SymMatrix4 bQuadric(bNorm[0], bNorm[1], bNorm[2], bd);
						bQuadric *= 1000.0;
						vertices[u].q += bQuadric;
						vertices[v].q += bQuadric;
					}
				}
			}
		}

		struct Edge
		{
			int u;
			int v;
			double cost;
			double targetPos[3];

			bool operator>(const Edge& o) const noexcept { return cost > o.cost; }
		};

		std::priority_queue<Edge, std::vector<Edge>, std::greater<Edge>> edgeQueue;

		auto calculateEdgeCost = [&](int u, int v) -> Edge {
			SymMatrix4 q = vertices[u].q;
			q += vertices[v].q;

			Edge e;
			e.u = u;
			e.v = v;
			e.targetPos[0] = 0.5 * (vertices[u].p[0] + vertices[v].p[0]);
			e.targetPos[1] = 0.5 * (vertices[u].p[1] + vertices[v].p[1]);
			e.targetPos[2] = 0.5 * (vertices[u].p[2] + vertices[v].p[2]);
			e.cost = q.evaluate(e.targetPos[0], e.targetPos[1], e.targetPos[2]);
			return e;
		};

		std::set<std::pair<int, int>> seenEdges;
		for (const auto& tri : triangles)
		{
			for (int j = 0; j < 3; ++j)
			{
				int u = tri.v[j];
				int v = tri.v[(j + 1) % 3];
				if (u > v) std::swap(u, v);
				if (seenEdges.insert({ u, v }).second)
				{
					edgeQueue.push(calculateEdgeCost(u, v));
				}
			}
		}

		size_t currentTriangles = triCount;

		while (currentTriangles > targetTriCount && !edgeQueue.empty())
		{
			Edge top = edgeQueue.top();
			edgeQueue.pop();

			int u = findRoot(findRoot, top.u);
			int v = findRoot(findRoot, top.v);
			if (u == v) continue;

			vertices[v].parent = u;
			vertices[u].p[0] = top.targetPos[0];
			vertices[u].p[1] = top.targetPos[1];
			vertices[u].p[2] = top.targetPos[2];
			vertices[u].q += vertices[v].q;

			for (auto& tri : triangles)
			{
				if (tri.deleted) continue;

				int t0 = findRoot(findRoot, tri.v[0]);
				int t1 = findRoot(findRoot, tri.v[1]);
				int t2 = findRoot(findRoot, tri.v[2]);

				if (t0 == t1 || t1 == t2 || t0 == t2)
				{
					tri.deleted = true;
					if (currentTriangles > 0) currentTriangles--;
				}
				else
				{
					tri.v[0] = t0;
					tri.v[1] = t1;
					tri.v[2] = t2;
				}
			}
		}

		outputIndices.clear();
		outputIndices.reserve(currentTriangles * 3);
		for (const auto& tri : triangles)
		{
			if (!tri.deleted)
			{
				outputIndices.push_back(static_cast<uint32_t>(findRoot(findRoot, tri.v[0])));
				outputIndices.push_back(static_cast<uint32_t>(findRoot(findRoot, tri.v[1])));
				outputIndices.push_back(static_cast<uint32_t>(findRoot(findRoot, tri.v[2])));
			}
		}

		OptimizeVertexCache(outputIndices, vertexCount);
		return true;
	}

	static bool WriteFileAtomically(const std::filesystem::path& outPath, const void* data, size_t size)
	{
		std::error_code ec;
		std::filesystem::create_directories(outPath.parent_path(), ec);
		std::filesystem::path tmpPath = outPath.string() + ".tmp";
		{
			std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
			if (!out.is_open()) return false;
			if (size > 0 && data)
			{
				out.write(reinterpret_cast<const char*>(data), size);
			}
			out.flush();
		}

		std::filesystem::rename(tmpPath, outPath, ec);
		if (ec)
		{
			std::filesystem::copy_file(tmpPath, outPath, std::filesystem::copy_options::overwrite_existing, ec);
			std::error_code ecRem;
			std::filesystem::remove(tmpPath, ecRem);
			if (ec) return false;
		}
		return true;
	}

	bool CookMeshes(const std::filesystem::path& inDir, const std::filesystem::path& outDir, CookCache* cache)
	{
		std::cout << "[dfcook] Cooking meshes from: " << inDir.string() << " to: " << outDir.string() << std::endl;
		if (!std::filesystem::exists(inDir)) return false;

		std::error_code ec;
		std::filesystem::create_directories(outDir, ec);

		for (const auto& entry : std::filesystem::recursive_directory_iterator(inDir, ec))
		{
			if (ec) break;
			if (!entry.is_regular_file()) continue;

			std::string ext = entry.path().extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

			if (ext == ".obj" || ext == ".fbx" || ext == ".dfmesh")
			{
				auto relPath = std::filesystem::relative(entry.path(), inDir, ec);
				if (ec) continue;

				auto outMeshPath = outDir / relPath;
				outMeshPath.replace_extension(".dfmesh");

				std::string vkey = relPath.generic_string();

				if (cache && std::filesystem::exists(outMeshPath) && cache->isUpToDate(entry.path(), vkey))
				{
					continue; // Up to date in cache
				}

				if (ext == ".dfmesh")
				{
					auto bytes = ReadDiskFile(entry.path());
					if (!bytes.empty())
					{
						WriteFileAtomically(outMeshPath, bytes.data(), bytes.size());
						std::cout << "[dfcook] Cooked dfmesh: " << relPath.string() << " -> " << outMeshPath.filename().string() << std::endl;
						if (cache) cache->update(entry.path(), vkey);
					}
				}
				else
				{
					// If target .dfmesh already exists in outMeshPath with valid DFMS header, preserve it and update cache
					if (std::filesystem::exists(outMeshPath))
					{
						auto existingBytes = ReadDiskFile(outMeshPath);
						if (existingBytes.size() >= 56 && std::memcmp(existingBytes.data(), "DFMS", 4) == 0)
						{
							if (cache) cache->update(entry.path(), vkey);
							continue;
						}
					}

					auto companionPath = entry.path();
					companionPath.replace_extension(".dfmesh");

					if (std::filesystem::exists(companionPath))
					{
						auto bytes = ReadDiskFile(companionPath);
						if (!bytes.empty())
						{
							WriteFileAtomically(outMeshPath, bytes.data(), bytes.size());
							std::cout << "[dfcook] Cooked companion dfmesh: " << companionPath.filename().string() << " -> " << outMeshPath.filename().string() << std::endl;
							if (cache) cache->update(entry.path(), vkey);
						}
					}
					else
					{
						std::string marker = "DFMESH_MARKER:" + entry.path().filename().string() + "\n";
						WriteFileAtomically(outMeshPath, marker.data(), marker.size());
						std::cout << "[dfcook] Cooked mesh marker: " << relPath.string() << " -> " << outMeshPath.filename().string() << std::endl;
						if (cache) cache->update(entry.path(), vkey);
					}
				}
			}
		}

		return true;
	}
}
