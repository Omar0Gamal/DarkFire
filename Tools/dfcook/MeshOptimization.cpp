// Mesh optimisation for dfcook: vertex-cache ordering and QEM simplification (LOD generation).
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

namespace df::cook
{
	struct SymMatrix4
	{
		double m[10]{}; // Symmetric 4x4 matrix stored as 10 doubles:
						// 00, 01, 02, 03, 11, 12, 13, 22, 23, 33

		SymMatrix4() = default;
		SymMatrix4(double a, double b, double c, double d)
		{
			m[0] = a * a;
			m[1] = a * b;
			m[2] = a * c;
			m[3] = a * d;
			m[4] = b * b;
			m[5] = b * c;
			m[6] = b * d;
			m[7] = c * c;
			m[8] = c * d;
			m[9] = d * d;
		}
		SymMatrix4& operator+=(const SymMatrix4& o)
		{
			for (int i = 0; i < 10; ++i) m[i] += o.m[i];
			return *this;
		}
		SymMatrix4& operator*=(double s)
		{
			for (int i = 0; i < 10; ++i) m[i] *= s;
			return *this;
		}

		double evaluate(double x, double y, double z) const
		{
			return m[0] * x * x + 2.0 * m[1] * x * y + 2.0 * m[2] * x * z + 2.0 * m[3] * x + m[4] * y * y +
				   2.0 * m[5] * y * z + 2.0 * m[6] * y + m[7] * z * z + 2.0 * m[8] * z + m[9];
		}
	};

	void optimizeVertexCache(std::vector<uint32_t>& indices, size_t vertexCount)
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

	namespace
	{
		// Garland-Heckbert quadric edge collapse over a union-find of vertices. Each collapse merges v into u at the
		// edge midpoint; boundary edges get a heavily weighted perpendicular plane so open borders keep their shape.
		class QemSimplifier
		{
		public:
			QemSimplifier(const std::vector<float>& positions, const std::vector<uint32_t>& inputIndices)
			{
				const size_t vertexCount = positions.size() / 3;
				m_vertices.resize(vertexCount);
				for (size_t i = 0; i < vertexCount; ++i)
				{
					m_vertices[i].p[0] = positions[i * 3 + 0];
					m_vertices[i].p[1] = positions[i * 3 + 1];
					m_vertices[i].p[2] = positions[i * 3 + 2];
					m_vertices[i].parent = static_cast<int>(i);
				}

				EdgeTriMap edgeTriMap;
				addFaceQuadrics(inputIndices, edgeTriMap);
				addBoundaryQuadrics(edgeTriMap);
				seedEdgeQueue();
			}

			void collapseUntil(size_t targetTriCount)
			{
				size_t currentTriangles = m_triangles.size();
				while (currentTriangles > targetTriCount && !m_edgeQueue.empty())
				{
					Edge top = m_edgeQueue.top();
					m_edgeQueue.pop();

					int u = findRoot(top.u);
					int v = findRoot(top.v);
					if (u == v) continue;

					m_vertices[v].parent = u;
					m_vertices[u].p[0] = top.targetPos[0];
					m_vertices[u].p[1] = top.targetPos[1];
					m_vertices[u].p[2] = top.targetPos[2];
					m_vertices[u].q += m_vertices[v].q;

					removeDegenerateTriangles(currentTriangles);
				}
				m_remainingTriangles = currentTriangles;
			}

			void emit(std::vector<uint32_t>& outputIndices)
			{
				outputIndices.clear();
				outputIndices.reserve(m_remainingTriangles * 3);
				for (const auto& tri : m_triangles)
				{
					if (!tri.deleted)
					{
						outputIndices.push_back(static_cast<uint32_t>(findRoot(tri.v[0])));
						outputIndices.push_back(static_cast<uint32_t>(findRoot(tri.v[1])));
						outputIndices.push_back(static_cast<uint32_t>(findRoot(tri.v[2])));
					}
				}
			}

		private:
			struct Vertex
			{
				double p[3];
				SymMatrix4 q;
				int parent = -1;
			};

			struct Triangle
			{
				int v[3];
				double n[3];
				bool deleted = false;
			};

			struct EdgeFaceRef
			{
				int triIdx;
				int u;
				int v;
			};
			using EdgeTriMap = std::map<std::pair<int, int>, std::vector<EdgeFaceRef>>;

			struct Edge
			{
				int u;
				int v;
				double cost;
				double targetPos[3];

				bool operator>(const Edge& o) const noexcept { return cost > o.cost; }
			};

			int findRoot(int i)
			{
				if (m_vertices[i].parent == i) return i;
				return m_vertices[i].parent = findRoot(m_vertices[i].parent);
			}

			// Face normals, the face plane quadric added to each corner, and the edge -> faces map.
			void addFaceQuadrics(const std::vector<uint32_t>& inputIndices, EdgeTriMap& edgeTriMap)
			{
				const size_t triCount = inputIndices.size() / 3;
				m_triangles.resize(triCount);
				for (size_t i = 0; i < triCount; ++i)
				{
					int v0 = static_cast<int>(inputIndices[i * 3 + 0]);
					int v1 = static_cast<int>(inputIndices[i * 3 + 1]);
					int v2 = static_cast<int>(inputIndices[i * 3 + 2]);
					Triangle& tri = m_triangles[i];
					tri.v[0] = v0;
					tri.v[1] = v1;
					tri.v[2] = v2;
					tri.n[0] = 0;
					tri.n[1] = 0;
					tri.n[2] = 0;

					const double* p0 = m_vertices[v0].p;
					const double* p1 = m_vertices[v1].p;
					const double* p2 = m_vertices[v2].p;
					double e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
					double e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
					double n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
						e1[0] * e2[1] - e1[1] * e2[0]};

					double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
					if (len > 1e-12)
					{
						n[0] /= len;
						n[1] /= len;
						n[2] /= len;
						tri.n[0] = n[0];
						tri.n[1] = n[1];
						tri.n[2] = n[2];

						double d = -(n[0] * p0[0] + n[1] * p0[1] + n[2] * p0[2]);
						SymMatrix4 K(n[0], n[1], n[2], d);
						m_vertices[v0].q += K;
						m_vertices[v1].q += K;
						m_vertices[v2].q += K;
					}

					for (int j = 0; j < 3; ++j)
					{
						int eu = tri.v[j];
						int ev = tri.v[(j + 1) % 3];
						edgeTriMap[{std::min(eu, ev), std::max(eu, ev)}].push_back({static_cast<int>(i), eu, ev});
					}
				}
			}

			// For each edge used by one face only, a plane through the edge perpendicular to that face (x1000).
			void addBoundaryQuadrics(const EdgeTriMap& edgeTriMap)
			{
				for (const auto& [edgeKey, refs] : edgeTriMap)
				{
					if (refs.size() != 1) continue;

					const auto& ref = refs[0];
					int u = ref.u;
					int v = ref.v;
					const auto& tri = m_triangles[ref.triIdx];

					const double* p0 = m_vertices[u].p;
					const double* p1 = m_vertices[v].p;
					double eDir[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
					double elen = std::sqrt(eDir[0] * eDir[0] + eDir[1] * eDir[1] + eDir[2] * eDir[2]);
					if (!(elen > 1e-12)) continue;

					eDir[0] /= elen;
					eDir[1] /= elen;
					eDir[2] /= elen;
					double bNorm[3] = {tri.n[1] * eDir[2] - tri.n[2] * eDir[1], tri.n[2] * eDir[0] - tri.n[0] * eDir[2],
						tri.n[0] * eDir[1] - tri.n[1] * eDir[0]};
					double bLen = std::sqrt(bNorm[0] * bNorm[0] + bNorm[1] * bNorm[1] + bNorm[2] * bNorm[2]);
					if (!(bLen > 1e-12)) continue;

					bNorm[0] /= bLen;
					bNorm[1] /= bLen;
					bNorm[2] /= bLen;
					double bd = -(bNorm[0] * p0[0] + bNorm[1] * p0[1] + bNorm[2] * p0[2]);
					SymMatrix4 bQuadric(bNorm[0], bNorm[1], bNorm[2], bd);
					bQuadric *= 1000.0;
					m_vertices[u].q += bQuadric;
					m_vertices[v].q += bQuadric;
				}
			}

			Edge edgeCost(int u, int v) const
			{
				SymMatrix4 q = m_vertices[u].q;
				q += m_vertices[v].q;

				Edge e;
				e.u = u;
				e.v = v;
				e.targetPos[0] = 0.5 * (m_vertices[u].p[0] + m_vertices[v].p[0]);
				e.targetPos[1] = 0.5 * (m_vertices[u].p[1] + m_vertices[v].p[1]);
				e.targetPos[2] = 0.5 * (m_vertices[u].p[2] + m_vertices[v].p[2]);
				e.cost = q.evaluate(e.targetPos[0], e.targetPos[1], e.targetPos[2]);
				return e;
			}

			// Every unique edge once, in face order, costed with the initial quadrics.
			void seedEdgeQueue()
			{
				std::set<std::pair<int, int>> seenEdges;
				for (const auto& tri : m_triangles)
				{
					for (int j = 0; j < 3; ++j)
					{
						int u = tri.v[j];
						int v = tri.v[(j + 1) % 3];
						if (u > v) std::swap(u, v);
						if (seenEdges.insert({u, v}).second)
						{
							m_edgeQueue.push(edgeCost(u, v));
						}
					}
				}
			}

			// Remaps live triangles to their root vertices and deletes the ones that collapsed.
			void removeDegenerateTriangles(size_t& currentTriangles)
			{
				for (auto& tri : m_triangles)
				{
					if (tri.deleted) continue;

					int t0 = findRoot(tri.v[0]);
					int t1 = findRoot(tri.v[1]);
					int t2 = findRoot(tri.v[2]);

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

			std::vector<Vertex> m_vertices;
			std::vector<Triangle> m_triangles;
			std::priority_queue<Edge, std::vector<Edge>, std::greater<Edge>> m_edgeQueue;
			size_t m_remainingTriangles = 0;
		};
	}

	bool simplifyMeshQEM(const std::vector<float>& positions, const std::vector<uint32_t>& inputIndices,
		float targetRatio, std::vector<uint32_t>& outputIndices)
	{
		size_t vertexCount = positions.size() / 3;
		size_t triCount = inputIndices.size() / 3;
		if (vertexCount < 4 || triCount < 4)
		{
			outputIndices = inputIndices;
			optimizeVertexCache(outputIndices, vertexCount);
			return true;
		}

		size_t targetTriCount = static_cast<size_t>(triCount * std::clamp(targetRatio, 0.05f, 1.0f));
		if (targetTriCount >= triCount)
		{
			outputIndices = inputIndices;
			optimizeVertexCache(outputIndices, vertexCount);
			return true;
		}

		QemSimplifier simplifier(positions, inputIndices);
		simplifier.collapseUntil(targetTriCount);
		simplifier.emit(outputIndices);

		optimizeVertexCache(outputIndices, vertexCount);
		return true;
	}
}
